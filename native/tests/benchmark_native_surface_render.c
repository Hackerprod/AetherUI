/* Benchmark del render propio por la ABI publica (roadmap T0.7, primer incremento).
 *
 * Compila sin cambios contra main y contra la rama del render propio: si la
 * cabecera aether_text_host.h existe, mide la ruta general con texto
 * (aether_surface_render_with_text); si no, mide aether_surface_render y omite
 * las escenas con texto. Asi las dos lineas base salen del mismo codigo.
 *
 * Que mide, por escena y tamano: estilo, layout y construccion de la lista (una
 * vez, del motor, solo como contexto), primer cuadro en frio, y despues N
 * cuadros de la misma escena: P50, P95, P99, minimo, maximo y media del render,
 * P50 de aether_surface_copy_frame, memoria residente y pico del proceso.
 * Es un repintado completo de una escena que no cambia, salvo "escala", que
 * cambia el tamano de letra en cada cuadro (ver scale_px), y las "dano_*", que
 * cambian una sola cosa por cuadro. Todavia no hay etapas
 * internas (preparacion, resolucion, rasterizado), ni cuenta de asignaciones,
 * ni escenas animadas; llegan con T1.2 y T2.3.
 *
 * Uso:
 *   aether_native_surface_render_benchmark Regular.ttf Bold.ttf
 *       [--frames N] [--warmup N] [--scene nombre] [--size 720p|1080p|4k]
 *       [--reference] [--commit texto]
 * --warmup (por defecto 10) son cuadros que se pintan y no se cuentan, despues
 * del primero en frio.
 * Salida: un documento JSON por stdout. "4k" es 1920x1080 CSS a escala 2
 * (3840x2160 fisicos). El pico de memoria es del proceso entero: para una cifra
 * limpia por escena, una ejecucion por escena con --scene y --size.
 * La memoria solo se mide en Linux; en otros sistemas sale -1. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include <aether/aether.h>
#if defined(__has_include)
#if __has_include(<aether/aether_text_host.h>)
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#define BENCH_TEXT 1
#endif
#endif
#ifndef BENCH_TEXT
#define BENCH_TEXT 0
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static double now_ms(void) {LARGE_INTEGER f,c;QueryPerformanceFrequency(&f);QueryPerformanceCounter(&c);return (double)c.QuadPart*1000.0/(double)f.QuadPart;}
static double status_mib(const char* key) {(void)key;return -1;}
static void machine(char* out,size_t n) {snprintf(out,n,"windows");}
#else
#include <time.h>
static double now_ms(void) {struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (double)t.tv_sec*1e3+(double)t.tv_nsec/1e6;}
static double status_mib(const char* key) {
    FILE* f=fopen("/proc/self/status","r");char line[256];long kb=-1;if(!f)return -1;
    while(fgets(line,sizeof line,f))if(!strncmp(line,key,strlen(key))){sscanf(line+strlen(key),"%ld",&kb);break;}
    fclose(f);return kb<0?-1:(double)kb/1024.0;
}
static void machine(char* out,size_t n) {
    FILE* f=fopen("/proc/cpuinfo","r");char line[256];snprintf(out,n,"desconocida");if(!f)return;
    while(fgets(line,sizeof line,f))if(!strncmp(line,"model name",10)){char* v=strchr(line,':');if(v){v+=2;v[strcspn(v,"\n")]=0;snprintf(out,n,"%s",v);}break;}
    fclose(f);
}
#endif
#define DIE(...) do{fprintf(stderr,__VA_ARGS__);fprintf(stderr,"\n");exit(2);}while(0)
#define OK(x) do{aether_status_t s_=(x);if(s_!=AETHER_OK)DIE("estado %d en la linea %d",(int)s_,__LINE__);}while(0)

static aether_text_metrics_t fake_measure(const char* text,const aether_computed_style_t* style,float max_width,void* user) {
    aether_text_metrics_t m={(float)strlen(text)*8,16,12};(void)style;(void)max_width;(void)user;return m;
}
static unsigned char* slurp(const char* path,size_t* n) {
    FILE* f=fopen(path,"rb");if(!f)DIE("no se puede abrir %s",path);fseek(f,0,SEEK_END);long size=ftell(f);fseek(f,0,SEEK_SET);
    unsigned char* b=malloc((size_t)size);if(!b||fread(b,1,(size_t)size,f)!=(size_t)size)DIE("no se puede leer %s",path);fclose(f);*n=(size_t)size;return b;
}
static int by_value(const void* a,const void* b) {const double x=*(const double*)a,y=*(const double*)b;return x<y?-1:x>y;}
static double percentile(const double* sorted,int n,double p) {int i=(int)(p*n+0.999999)-1;if(i<0)i=0;if(i>=n)i=n-1;return sorted[i];}

/* ---- Escenas ---------------------------------------------------------------- */
#define CARD(k,v,d) "<div class='card'><p class='k'>" k "</p><p class='v'>" v "</p><p class='d'>" d "</p><div class='bar'></div></div>"
#define SHELL(top,cards,panel) "<body><div class='app'><div class='side'><div class='logo'>AetherUI</div><div class='nav'>Inicio</div><div class='nav'>Env\xc3\xados</div><div class='nav on'>Panel</div><div class='nav'>Ajustes</div></div><div class='main'><div class='top'>" top "</div><div class='grid'>" cards "</div><div class='panel'>" panel "</div></div></div></body>"
#define CARDS CARD("Usuarios activos","12.480","+4,2 % esta semana") CARD("Env\xc3\xados hoy","1.932","Latinoam\xc3\xa9rica: 71 %") CARD("Ingresos","$ 48.210","Comisi\xc3\xb3n media 2,9 %") CARD("Tiempo medio","3 min 12 s","Objetivo: 4 min") CARD("Incidencias","7","2 sin asignar") CARD("Satisfacci\xc3\xb3n","4,8 / 5","1.204 valoraciones")
#define LOG "<p class='log'>09:41 Pago confirmado por la pasarela. El motor parte las l\xc3\xadneas y el render propio dibuja cada fragmento con sus propios glifos.</p><p class='log'>09:38 Nuevo env\xc3\xado a Bogot\xc3\xa1. Todo en orden: \xc3\xb1, \xc3\xbc y \xc2\xbf tambi\xc3\xa9n se ven.</p>"
#define P4 LOG LOG LOG LOG
#define BASE "body{font-family:sans-serif;font-size:14px;color:#e2e8f0}.app{display:flex;height:100vh;background:#0f172a}.side{width:220px;padding:16px;background:#111827;display:flex;flex-direction:column;gap:8px}.logo{height:40px;background:#6366f1;color:#fff;font-weight:700;font-size:18px;padding:8px 12px}.nav{height:36px;background:#1f2937;padding:9px 12px}.nav.on{background:#4f46e5;color:#fff;font-weight:700}.main{flex:1;padding:24px;display:flex;flex-direction:column;gap:16px}.top{height:56px;background:#1e293b;padding:12px 16px}h1{font-size:24px;font-weight:700;color:#fff}h2{font-size:16px;font-weight:700;margin-bottom:8px}.grid{display:grid;grid-template-columns:repeat(3,1fr);gap:16px}.card{height:140px;padding:16px;background:#1e293b}.k{font-size:12px;color:#94a3b8}.v{font-size:28px;font-weight:700;color:#fff}.d{font-size:12px;color:#94a3b8}.bar{height:8px;margin-top:12px;background:#22c55e}.panel{flex:1;background:#1e293b;padding:16px;overflow:hidden}.log{margin-bottom:6px;line-height:20px}"
/* Rejilla de 10x10 baldosas que cubre la pagina (escenas dano_1, dano_10 y dano_100). */
#define TROW(k) "<div class='r r" #k "'><div class='c0'></div><div class='c1'></div><div class='c2'></div><div class='c3'></div><div class='c4'></div><div class='c5'></div><div class='c6'></div><div class='c7'></div><div class='c8'></div><div class='c9'></div></div>"
#define TILES "<body><div class='g'>" TROW(0) TROW(1) TROW(2) TROW(3) TROW(4) TROW(5) TROW(6) TROW(7) TROW(8) TROW(9) "</div></body>"
#define TILE_BASE ".g{height:100vh;background:#0f172a}.r{display:flex;height:10vh}.r div{flex:1;background:#1e293b}.c1,.c3,.c5,.c7,.c9{background:#334155}"
/* scaled: si no es NULL, la escena cambia de tamano de letra en cada cuadro. Es un
 * formato con un %.3f que recibe el tamano en px; cada cuadro se reconstruye la lista
 * (fuera del tiempo medido) con el siguiente de scale_steps tamanos distintos, para
 * medir la cache de glifos cuando no le cabe todo lo que ve. */
typedef struct { const char* name; const char* what; int text; const char* html; const char* css; const char* scaled; } BenchScene;
#ifndef SCALE_STEPS
#define SCALE_STEPS 320
#endif
static double scale_px(int frame) {return 8.0+0.125*(double)(((frame%SCALE_STEPS)*97)%SCALE_STEPS);}
#define PLAIN "<body><div class='app'><div class='side'><div class='logo'></div><div class='nav'></div><div class='nav'></div><div class='nav on'></div><div class='nav'></div></div><div class='main'><div class='top'></div><div class='grid'><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div></div><div class='panel'></div></div></div></body>"
#define RADIUS(r) ".logo,.nav,.top,.card,.panel{border-radius:" r "}.bar{border-radius:4px}" /* el panel recorta (overflow:hidden) con esos radios */
#define GRADIENTS ".top,.card{background:linear-gradient(90deg,#4f46e5,#06b6d4)}.logo,.nav,.panel{background:linear-gradient(160deg,#818cf8,#4f46e5 60%,#0f172a)}"
#define BORDERS ".logo,.nav,.top,.card,.panel{border:2px solid #334155}"
#define DASHED ".card{border:2px dashed #334155}" /* solo las tarjetas: el anillo discontinuo pasa entero al oraculo */
/* Solo logo, menu y tarjetas: cuando se escribio, con la cabecera y el panel el
 * modelo de coste de los bordes por lado (1024 por pixel del anillo) pasaba del
 * tope a 1080p, tambien con esquinas rectas. SIDES_ALL pone los mismos bordes en
 * las cinco clases; se pinta desde que solo se cobran los pixeles muestreados. */
#define SIDE_RULE "{border-top:4px solid #4f46e5;border-right:1px solid #94a3b8;border-bottom:3px solid #0f172a;border-left:2px solid #06b6d4}"
#define SIDES ".logo,.nav,.card" SIDE_RULE
#define SHADOWS ".card,.top,.panel{box-shadow:0 4px 12px rgba(0,0,0,.4)}"
#define SIDES_ALL ".logo,.nav,.top,.card,.panel" SIDE_RULE
/* T4.4: estilos de borde en lados rectos; las tarjetas llevan un estilo distinto
 * por lado y el menu y el logo, inset y outset. */
#define STYLES ".card{border-width:6px 4px 5px 3px;border-style:dotted double groove ridge;border-color:#4f46e5 #94a3b8 #0f172a #06b6d4}.nav{border:3px inset #64748b}.logo{border:4px outset #64748b}"
/* T4.4, tercer paso: los mismos sin punteado y con radios por esquina y elipticos. */
#define STYLES_ROUND ".card{border-width:6px 4px 5px 3px;border-style:double groove ridge double;border-color:#4f46e5 #94a3b8 #0f172a #06b6d4;border-radius:18px 8px 14px 4px/12px 16px 6px 10px}.nav{border:3px inset #64748b;border-radius:8px}.logo{border:4px outset #64748b;border-radius:14px}"
#define STYLES_DOT_ROUND ".card{border-width:6px 4px 5px 3px;border-style:dotted dotted dotted double;border-color:#4f46e5 #94a3b8 #0f172a #06b6d4;border-radius:18px 8px 14px 4px/12px 16px 6px 10px}.nav{border:3px dotted #64748b;border-radius:8px}.logo{border:4px dotted #64748b;border-radius:50%}"
static const BenchScene scenes[]={
    {"planos","cajas de color sin texto",0,
        "<body><div class='app'><div class='side'><div class='logo'></div><div class='nav'></div><div class='nav'></div><div class='nav on'></div><div class='nav'></div></div><div class='main'><div class='top'></div><div class='grid'><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div></div><div class='panel'></div></div></div></body>",
        BASE,NULL},
    {"sombras","cajas con sombra desenfocada, sin texto",0,
        "<body><div class='app'><div class='side'><div class='logo'></div><div class='nav'></div><div class='nav'></div><div class='nav on'></div><div class='nav'></div></div><div class='main'><div class='top'></div><div class='grid'><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div><div class='card'><div class='bar'></div></div></div><div class='panel'></div></div></div></body>",
        BASE ".card,.top,.panel{box-shadow:0 4px 12px rgba(0,0,0,.4)}",NULL},
    {"interfaz","interfaz simple con texto",1,SHELL("<h1>Panel de control</h1>",CARDS,"<h2>Registro de eventos</h2>" LOG),BASE,NULL},
    {"panel","panel complejo: radios, trazos, bordes por lado, degradados y texto",1,SHELL("<h1>Panel de control</h1>",CARDS,"<h2>Registro de eventos</h2>" LOG),
        BASE ".card,.panel,.nav,.logo{border-radius:12px}.bar{border-radius:4px}.card{border:1px solid #334155}.top{background:linear-gradient(90deg,#4f46e5,#06b6d4)}.panel{border-style:solid;border-width:1px 1px 1px 4px;border-color:#334155 #334155 #334155 #22c55e;border-radius:0}.logo{background:linear-gradient(180deg,#818cf8,#4f46e5)}",NULL},
    {"texto","texto abundante",1,SHELL("<h1>Registro completo</h1>","","<h2>Eventos</h2>" P4 P4 P4 P4 P4 P4),BASE ".grid{display:none}",NULL},
    {"escala","texto que cambia de tamano en cada cuadro (320 tamanos distintos)",1,SHELL("<h1>Registro completo</h1>","","<h2>Eventos</h2>" P4),BASE ".grid{display:none}",
        BASE ".grid{display:none}.log,h2{font-size:%.3fpx}"},
    /* Dano parcial (T2.5): la interfaz con un solo cambio por cuadro, de menor a mayor
     * superficie. El cuadro siguiente se reconstruye fuera del tiempo, como en "escala". */
    {"dano_menu","interfaz; cada cuadro cambia el ancho de un elemento del menu lateral",1,SHELL("<h1>Panel de control</h1>",CARDS,"<h2>Registro de eventos</h2>" LOG),BASE,
        BASE ".nav.on{width:%.3fpx}"},
    {"dano_cabecera","interfaz; cada cuadro mueve el titulo de la cabecera",1,SHELL("<h1>Panel de control</h1>",CARDS,"<h2>Registro de eventos</h2>" LOG),BASE,
        BASE ".top{padding-left:%.3fpx}"},
    {"dano_total","interfaz; cada cuadro cambia el color de fondo de toda la pagina",1,SHELL("<h1>Panel de control</h1>",CARDS,"<h2>Registro de eventos</h2>" LOG),BASE,
        BASE ".app{background:rgb(15,23,%.0f)}"},
    /* Scroll por composicion (T5.4): el registro largo dentro del panel (overflow
     * hidden) sube un numero entero de pixeles en cada cuadro. */
    {"scroll_lista","interfaz; el registro largo del panel se desplaza un numero entero de pixeles en cada cuadro",1,SHELL("<h1>Panel de control</h1>","","<h2>Eventos</h2>" P4 P4 P4 P4 P4 P4),BASE ".grid{display:none}",
        BASE ".grid{display:none}.panel h2{margin-top:-%.0fpx}"},
    /* Capas guardadas (T5.3, ABI 0.52): el panel con el registro largo es un grupo de
     * opacidad cuya opacidad cambia en cada cuadro (0,08 a 0,48); su contenido no
     * cambia. Con los grupos en la lista (escenas "capa_*"), el nucleo compone la
     * capa guardada; contra una base sin ABI 0.52 la opacidad va en cada orden. */
    {"capa_opacidad","interfaz; el panel con el registro largo cambia de opacidad en cada cuadro",1,SHELL("<h1>Panel de control</h1>","","<h2>Eventos</h2>" P4 P4 P4 P4 P4 P4),BASE ".grid{display:none}.panel{opacity:0.5}",
        BASE ".grid{display:none}.panel{opacity:0.%02.0f}"},
    {"capa_scroll","scroll_lista con el panel como grupo de opacidad (0,9): el registro se desplaza dentro de la capa",1,SHELL("<h1>Panel de control</h1>","","<h2>Eventos</h2>" P4 P4 P4 P4 P4 P4),BASE ".grid{display:none}.panel{opacity:0.9}",
        BASE ".grid{display:none}.panel{opacity:0.9}.panel h2{margin-top:-%.0fpx}"},
    {"opacidad_plegada","la misma escena que capa_opacidad con la opacidad multiplicada en cada orden (lista sin grupos)",1,SHELL("<h1>Panel de control</h1>","","<h2>Eventos</h2>" P4 P4 P4 P4 P4 P4),BASE ".grid{display:none}.panel{opacity:0.5}",
        BASE ".grid{display:none}.panel{opacity:0.%02.0f}"},
    /* Dano por rectangulos (T2.5, T5.2): rejilla de 10x10 baldosas que cubre la
     * pagina; cada cuadro cambia el color de 1 baldosa (1 % del area), de una fila
     * de 10 (10 %) o de las 100 (100 %). */
    {"dano_1","rejilla de 100 baldosas; cada cuadro cambia el color de una",0,TILES,TILE_BASE,TILE_BASE ".r4 .c6{background:rgb(%.0f,40,90)}"},
    {"dano_10","rejilla de 100 baldosas; cada cuadro cambia el color de una fila de 10",0,TILES,TILE_BASE,TILE_BASE ".r4 div{background:rgb(%.0f,40,90)}"},
    {"dano_100","rejilla de 100 baldosas; cada cuadro cambia el color de todas",0,TILES,TILE_BASE,TILE_BASE ".r div{background:rgb(%.0f,40,90)}"},
    /* Radios (T4.2): las mismas cajas de "planos" con radio uniforme y con radios
     * distintos por esquina y elipticos, para medir lo que cuesta cada forma. */
    {"radios","cajas de color sin texto, radio uniforme",0,PLAIN,BASE RADIUS("16px"),NULL},
    {"radios_esquina","cajas de color sin texto, radios distintos por esquina y elipticos",0,PLAIN,BASE RADIUS("24px 6px 16px 2px / 12px 18px 6px 24px"),NULL},
    {"degradados_radio","degradados sin texto, radio uniforme",0,PLAIN,BASE RADIUS("16px") GRADIENTS,NULL},
    {"degradados_esquina","degradados sin texto, radios distintos por esquina y elipticos",0,PLAIN,BASE RADIUS("24px 6px 16px 2px / 12px 18px 6px 24px") GRADIENTS,NULL},
    {"bordes_radio","bordes de un color sin texto, radio uniforme",0,PLAIN,BASE RADIUS("16px") BORDERS,NULL},
    {"bordes_esquina","bordes de un color sin texto, radios distintos por esquina y elipticos",0,PLAIN,BASE RADIUS("24px 6px 16px 2px / 12px 18px 6px 24px") BORDERS,NULL},
    {"bordes_discontinuos","bordes discontinuos en las tarjetas, sin texto ni radios",0,PLAIN,BASE DASHED,NULL},
    {"bordes_estilos","bordes punteados, dobles, groove, ridge, inset y outset, sin texto ni radios",0,PLAIN,BASE STYLES,NULL},
    {"bordes_estilos_radio","bordes dobles, groove, ridge, inset y outset con radios, sin texto",0,PLAIN,BASE STYLES_ROUND,NULL},
    {"bordes_punteado_radio","bordes punteados con radios por esquina, elipticos y en circulo, sin texto",0,PLAIN,BASE STYLES_DOT_ROUND,NULL},
    {"discontinuos_radio","bordes discontinuos en las tarjetas, sin texto, radio uniforme",0,PLAIN,BASE RADIUS("16px") DASHED,NULL},
    {"discontinuos_esquina","bordes discontinuos en las tarjetas, sin texto, radios distintos por esquina y elipticos",0,PLAIN,BASE RADIUS("24px 6px 16px 2px / 12px 18px 6px 24px") DASHED,NULL},
    {"bordes_lados","bordes de color y grosor distintos por lado sin texto, esquinas rectas",0,PLAIN,BASE SIDES,NULL},
    {"bordes_lados_esquina","bordes de color y grosor distintos por lado sin texto, radios distintos por esquina y elipticos",0,PLAIN,BASE RADIUS("24px 6px 16px 2px / 12px 18px 6px 24px") SIDES,NULL},
    {"bordes_lados_todas","bordes de color y grosor distintos por lado en las cinco clases de caja, sin texto, esquinas rectas",0,PLAIN,BASE SIDES_ALL,NULL},
    {"bordes_lados_todas_esquina","bordes por lado en las cinco clases de caja, sin texto, radios distintos por esquina y elipticos",0,PLAIN,BASE RADIUS("24px 6px 16px 2px / 12px 18px 6px 24px") SIDES_ALL,NULL},
    /* Sombras con radios (T4.2, septimo paso): las sombras de "sombras" sobre las
     * cajas de "radios" y "radios_esquina". */
    {"sombras_radio","cajas con sombra desenfocada, sin texto, radio uniforme",0,PLAIN,BASE RADIUS("16px") SHADOWS,NULL},
    {"sombras_esquina","cajas con sombra desenfocada, sin texto, radios distintos por esquina y elipticos",0,PLAIN,BASE RADIUS("24px 6px 16px 2px / 12px 18px 6px 24px") SHADOWS,NULL},
    /* T4.7: la ventana recorta con radios y, dentro, el panel con los suyos
     * (texto bajo dos recortes redondeados); las tarjetas llevan borde bajo el
     * recorte de la ventana. Antes de T4.7 la CPU rechazaba esta escena. */
    /* T4.7, segundo paso: las sombras rectangulares de "sombras" bajo un recorte
     * redondeado (la zona principal recorta con radios); antes se rechazaban. */
    {"sombras_recorte","cajas con sombra desenfocada bajo un recorte redondeado, sin texto",0,PLAIN,BASE SHADOWS ".main{overflow:hidden;border-radius:40px}",NULL},
    {"sombras_recorte_esquina","cajas con sombra desenfocada bajo un recorte con radios distintos por esquina y elipticos, sin texto",0,PLAIN,BASE SHADOWS ".main{overflow:hidden;border-radius:60px 20px 40px 10px / 30px 50px 20px 60px}",NULL},
    {"sombras_radio_recorte","cajas con radio y sombra desenfocada bajo un recorte redondeado, sin texto",0,PLAIN,BASE RADIUS("16px") SHADOWS ".main{overflow:hidden;border-radius:40px}",NULL},
    {"sombras_radio_recorte_esquina","cajas con radios elipticos y sombra desenfocada bajo un recorte con radios distintos por esquina, sin texto",0,PLAIN,BASE ".card,.top,.panel{border-radius:24px 8px 18px 4px / 12px 20px 8px 16px}" SHADOWS ".main{overflow:hidden;border-radius:60px 20px 40px 10px / 30px 50px 20px 60px}",NULL},
    {"recortes_anidados","interfaz con texto, ventana y panel que recortan con radios, tarjetas con borde",1,SHELL("<h1>Panel de control</h1>",CARDS,"<h2>Registro de eventos</h2>" LOG),BASE RADIUS("12px") ".app{overflow:hidden;border-radius:20px}.card{border:1px solid #334155}",NULL},
};
typedef struct { const char* name; int css_width,css_height; unsigned quarters; } BenchSize;
static const BenchSize sizes[]={{"720p",1280,720,4},{"1080p",1920,1080,4},{"4k",1920,1080,8}};

typedef struct { aether_doc_t doc; aether_style_runtime_t runtime; aether_style_map_t styles; aether_layout_engine_t engine; aether_layout_result_t layout; aether_display_list_builder_t builder; aether_display_list_t list; double style_ms,layout_ms,list_ms; } Built;
static Built build(const BenchScene* scene,const char* css,const BenchSize* size,void* host) {
    Built b;memset(&b,0,sizeof b);const float w=(float)size->css_width,h=(float)size->css_height;
    const double t0=now_ms();
    OK(aether_doc_create(&b.doc));OK(aether_doc_parse_html(b.doc,scene->html));
    aether_style_runtime_options_t options={0};aether_style_environment_t env={w,h,1,16,0,0,0};int64_t sheet=0;aether_style_update_t* updates=NULL;
    OK(aether_style_runtime_create(&options,&env,NULL,NULL,&b.runtime));
    OK(aether_style_runtime_add_stylesheet(b.runtime,"*{margin:0;padding:0;border:0;box-sizing:border-box}html,body,div,p,h1,h2{display:block;}",0,"reset",&sheet,NULL));
    OK(aether_style_runtime_add_stylesheet(b.runtime,css,2,"consumer",&sheet,NULL));
    const int32_t count=aether_style_runtime_resolve_subtree(b.runtime,aether_doc_get_document_element(b.doc),&updates);if(count<0)DIE("resolve_subtree");aether_style_updates_free(updates,count);
    OK(aether_style_runtime_create_resolved_style_map(b.runtime,b.doc,&b.styles));
    const double t1=now_ms();
#if BENCH_TEXT
    if(host) {
        OK(aether_layout_create(aether_text_host_measure,host,&b.engine));
        aether_layout_set_contextual_text_measurer(b.engine,aether_text_host_measure_contextual,host);
        aether_layout_set_text_measure_options(b.engine,AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
        OK(aether_layout_set_font_metrics(b.engine,aether_text_host_font_metrics,host));
    } else
#endif
    OK(aether_layout_create(fake_measure,NULL,&b.engine));
    OK(aether_layout_layout(b.engine,b.doc,b.styles,w,h,NULL,NULL,&b.layout));
    const double t2=now_ms();
#if BENCH_TEXT
    if(host) {
        OK(aether_display_list_builder_create(aether_text_host_measure,host,&b.builder));
        aether_display_list_builder_set_contextual_text_measurer(b.builder,aether_text_host_measure_contextual,host);
    } else
#endif
    OK(aether_display_list_builder_create(fake_measure,NULL,&b.builder));
#ifdef AETHER_CAPABILITY_OPACITY_GROUPS
    /* Escenas "capa_*" (T5.3): la lista conserva los grupos de opacidad (ABI 0.52). */
    if(strncmp(scene->name,"capa_",5)==0)OK(aether_display_list_builder_set_opacity_groups(b.builder,AETHER_TRUE));
#endif
    OK(aether_display_list_build(b.builder,b.layout,NULL,&b.list));
    b.style_ms=t1-t0;b.layout_ms=t2-t1;b.list_ms=now_ms()-t2;(void)host;return b;
}
static void destroy(Built* b) {aether_display_list_destroy(b->list);aether_display_list_builder_destroy(b->builder);aether_layout_result_destroy(b->layout);aether_layout_destroy(b->engine);aether_style_map_destroy(b->styles);aether_style_runtime_destroy(b->runtime);aether_doc_destroy(b->doc);}

static unsigned long long last_work;static unsigned last_glyphs;static int last_reason;
static aether_status_t paint(aether_surface_t surface,aether_display_list_t list,void* host,int reference) {
#if BENCH_TEXT
    aether_surface_render_report_t report;memset(&report,0,sizeof report);report.size=sizeof report;
    const aether_status_t status=aether_surface_render_with_text(surface,list,host,reference?AETHER_SURFACE_RENDER_REFERENCE:0,&report);
    last_work=report.raster_work;last_glyphs=report.glyphs;last_reason=(int)report.first_issue_reason;return status;
#else
    (void)host;(void)reference;last_work=0;last_glyphs=0;last_reason=0;return aether_surface_render(surface,list);
#endif
}

int main(int argc,char** argv) {
    if(argc<3)DIE("uso: %s Regular.ttf Bold.ttf [--frames N] [--warmup N] [--scene nombre] [--size 720p|1080p|4k] [--reference] [--commit texto]",argv[0]);
    int frames=200,warmup=10,reference=0;const char* only_scene=NULL;const char* only_size=NULL;const char* commit="sin indicar";
    for(int i=3;i<argc;++i) {
        if(!strcmp(argv[i],"--frames")&&i+1<argc)frames=atoi(argv[++i]);
        else if(!strcmp(argv[i],"--warmup")&&i+1<argc)warmup=atoi(argv[++i]);
        else if(!strcmp(argv[i],"--scene")&&i+1<argc)only_scene=argv[++i];
        else if(!strcmp(argv[i],"--size")&&i+1<argc)only_size=argv[++i];
        else if(!strcmp(argv[i],"--commit")&&i+1<argc)commit=argv[++i];
        else if(!strcmp(argv[i],"--reference"))reference=1;
        else DIE("argumento desconocido: %s",argv[i]);
    }
    if(frames<1||frames>100000||warmup<0||warmup>100000)DIE("--frames o --warmup fuera de rango");
    void* host=NULL;
#if BENCH_TEXT
    {
        size_t regular_size=0,bold_size=0;unsigned char* regular=slurp(argv[1],&regular_size);unsigned char* bold=slurp(argv[2],&bold_size);
        aether_text_host_t created=NULL;OK(aether_text_host_create(&created));
        OK(aether_text_host_add_font(created,"DejaVu Sans",400,regular,regular_size));OK(aether_text_host_add_font(created,"DejaVu Sans",700,bold,bold_size));
        OK(aether_text_host_add_alias(created,"sans-serif","DejaVu Sans"));host=created;free(regular);free(bold);
    }
#else
    (void)slurp;if(reference)DIE("--reference necesita la ruta general con texto");
#endif
    char cpu[160];machine(cpu,sizeof cpu);
    const uint32_t abi=aether_abi_version();
    printf("{\n \"herramienta\": \"aether_native_surface_render_benchmark\",\n \"commit\": \"%s\",\n \"abi\": \"%u.%u\",\n \"ruta\": \"%s\",\n \"rasterizado\": \"%s\",\n",commit,
        (unsigned)AETHER_ABI_VERSION_GET_MAJOR(abi),(unsigned)AETHER_ABI_VERSION_GET_MINOR(abi),BENCH_TEXT?"aether_surface_render_with_text":"aether_surface_render",reference?"referencia pixel a pixel":"por defecto");
#if defined(__clang__)
    printf(" \"compilador\": \"clang %d.%d\",\n",__clang_major__,__clang_minor__);
#elif defined(__GNUC__)
    printf(" \"compilador\": \"gcc %d.%d\",\n",__GNUC__,__GNUC_MINOR__);
#elif defined(_MSC_VER)
    printf(" \"compilador\": \"msvc %d\",\n",_MSC_VER);
#else
    printf(" \"compilador\": \"desconocido\",\n");
#endif
#ifdef NDEBUG
    printf(" \"aserciones\": false,\n");
#else
    printf(" \"aserciones\": true,\n");
#endif
    printf(" \"maquina\": \"%s\",\n \"cuadros\": %d,\n \"calentamiento\": %d,\n \"resultados\": [",cpu,frames,warmup);
    double* times=malloc(sizeof(double)*(size_t)frames);double copies[9];if(!times)DIE("memoria");
    int printed=0,matched=0;
    for(size_t si=0;si<sizeof scenes/sizeof scenes[0];++si) for(size_t zi=0;zi<sizeof sizes/sizeof sizes[0];++zi) {
        const BenchScene* scene=&scenes[si];const BenchSize* size=&sizes[zi];
        if((only_scene&&strcmp(only_scene,scene->name))||(only_size&&strcmp(only_size,size->name)))continue;
        ++matched;
        printf("%s\n  {\"escena\": \"%s\", \"descripcion\": \"%s\", \"tamano\": \"%s\", \"ancho\": %d, \"alto\": %d",printed++?",":"",scene->name,scene->what,size->name,
            (int)(size->css_width*size->quarters/4),(int)(size->css_height*size->quarters/4));
        if(scene->text&&!host){printf(", \"estado\": \"omitida: esta biblioteca no pinta texto en la ruta general\"}");continue;}
        char scaled_css[4096];
        if(scene->scaled){snprintf(scaled_css,sizeof scaled_css,scene->scaled,scale_px(0));}
        Built b=build(scene,scene->scaled?scaled_css:scene->css,size,scene->text?host:NULL);
        aether_surface_t surface=NULL;OK(aether_surface_create_scaled(size->css_width,size->css_height,size->quarters,&surface));
        double start=now_ms();aether_status_t status=paint(surface,b.list,host,reference);const double first=now_ms()-start;
        printf(", \"comandos\": %d, \"estilo_ms\": %.3f, \"layout_ms\": %.3f, \"lista_ms\": %.3f",(int)aether_display_list_get_count(b.list),b.style_ms,b.layout_ms,b.list_ms);
        if(status!=AETHER_OK) {
            printf(", \"estado\": \"rechazada\", \"codigo\": %d, \"motivo\": %d, \"rechazo_ms\": %.3f}",(int)status,last_reason,first);
        } else {
            double sum=0;
            for(int i=0;i<warmup+frames;++i) {
                if(scene->scaled) {
                    /* El cuadro siguiente pinta otro tamano: se reconstruye fuera del tiempo. */
                    destroy(&b);snprintf(scaled_css,sizeof scaled_css,scene->scaled,scale_px(i+1));
                    b=build(scene,scaled_css,size,host);
                }
                start=now_ms();status=paint(surface,b.list,host,reference);const double t=now_ms()-start;
                if(status!=AETHER_OK){if(i<warmup)DIE("el calentamiento falla");DIE("el cuadro %d falla con estado %d (motivo %d)",i-warmup,(int)status,last_reason);}
                if(i>=warmup){times[i-warmup]=t;sum+=t;}
            }
            qsort(times,(size_t)frames,sizeof(double),by_value);
            aether_surface_frame_info info;memset(&info,0,sizeof info);info.struct_size=sizeof info;OK(aether_surface_copy_frame(surface,&info,NULL,0));
            unsigned char* pixels=malloc((size_t)info.byte_count);if(!pixels)DIE("memoria");unsigned long checksum=0;
            for(int i=0;i<9;++i){start=now_ms();OK(aether_surface_copy_frame(surface,&info,pixels,(size_t)info.byte_count));copies[i]=now_ms()-start;}
            qsort(copies,9,sizeof(double),by_value);
            for(size_t i=0;i<(size_t)info.byte_count;i+=4099)checksum+=pixels[i];
            /* Todas las escenas pintan un fondo opaco de lado a lado. Si la esquina inferior
             * derecha queda transparente, la biblioteca ha ignorado la escala de pantalla y
             * la medida no es comparable con otra que si llena el cuadro. */
            const int covers=info.byte_count>=4&&pixels[info.byte_count-1]!=0;
            /* AETHER_BENCH_DUMP=ruta: guarda los bytes del ultimo cuadro para compararlo
             * pixel a pixel con otra version (la suma de control solo mira uno de cada 4099). */
            {const char* dump=getenv("AETHER_BENCH_DUMP");
             if(dump&&*dump){FILE* f=fopen(dump,"wb");if(!f)DIE("no se puede escribir %s",dump);
              if(fwrite(pixels,1,(size_t)info.byte_count,f)!=(size_t)info.byte_count)DIE("escritura incompleta");fclose(f);}}
            free(pixels);
            printf(", \"estado\": \"ok\", \"primer_cuadro_ms\": %.3f, \"p50_ms\": %.3f, \"p95_ms\": %.3f, \"p99_ms\": %.3f, \"min_ms\": %.3f, \"max_ms\": %.3f, \"media_ms\": %.3f, \"copia_p50_ms\": %.3f, \"trabajo\": %llu, \"glifos\": %u, \"suma_control\": %lu, \"llena_el_cuadro\": %s, \"residente_mib\": %.1f, \"pico_proceso_mib\": %.1f}",
                first,percentile(times,frames,.50),percentile(times,frames,.95),percentile(times,frames,.99),times[0],times[frames-1],sum/frames,copies[4],last_work,last_glyphs,checksum,covers?"true":"false",status_mib("VmRSS:"),status_mib("VmHWM:"));
        }
        OK(aether_surface_destroy(surface));destroy(&b);fflush(stdout);
    }
    printf("\n ]\n}\n");free(times);
#if BENCH_TEXT
    OK(aether_text_host_destroy(host));
#endif
    if(!matched)DIE("ninguna escena o tamano coincide");
    return 0;
}
