#ifndef AETHER_TEXT_HOST_H
#define AETHER_TEXT_HOST_H
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Render propio, ruta general de display list.
 *
 * aether_surface_render() rechaza cualquier lista con texto, porque el
 * rasterizador necesita glifos ya resueltos. Este modulo cierra ese hueco sin
 * depender de DirectWrite, Pango ni FreeType: un "host de texto" propio que
 *   1. mide el texto para el layout (mismos callbacks que usa cualquier binding),
 *   2. resuelve cada DRAW_TEXT de la lista general a glifos y mascaras A8, y
 *   3. se los entrega al rasterizador del render propio.
 *
 * Alcance actual, a proposito pequeno y honesto:
 *   - Fuentes TrueType con contornos glyf (.ttf). Sin CFF/OTF, sin colecciones.
 *   - Texto LTR, un glifo por punto de codigo. Sin kerning, ligaduras ni bidi.
 *   - Fallback por glifo entre las fuentes registradas, en orden de registro.
 *   - Sin cursiva: el display list no transporta font-style.
 *   - El motor ya parte las lineas: cada DRAW_TEXT es una sola linea.
 *
 * Hilo: un host pertenece al hilo que lo crea. Medir y pintar mutan caches
 * internas, asi que no se comparte entre hilos.
 */
typedef struct aether_text_host_s* aether_text_host_t;

AETHER_API aether_status_t aether_text_host_create(aether_text_host_t* out_host);
AETHER_API aether_status_t aether_text_host_destroy(aether_text_host_t host);

/* Registra una cara. Los bytes se copian. `family` es el nombre CSS (se compara
 * sin distinguir mayusculas). `weight` es el peso CSS de la cara (1..1000). La
 * primera familia registrada es la familia por defecto: se usa cuando ninguna
 * familia de la lista CSS esta registrada.
 * AETHER_ERROR_UNSUPPORTED: la fuente no es TrueType/glyf valida para el decodificador. */
AETHER_API aether_status_t aether_text_host_add_font(aether_text_host_t host,
    const char* family, int32_t weight, const uint8_t* bytes, size_t size);
/* Hace que `alias` (por ejemplo "sans-serif", "system-ui", "Segoe UI") resuelva
 * a una familia ya registrada. */
AETHER_API aether_status_t aether_text_host_add_alias(aether_text_host_t host,
    const char* alias, const char* family);

/* Callbacks listos para el motor. `user_data` debe ser el aether_text_host_t.
 *   aether_layout_set_contextual_text_measurer(engine, aether_text_host_measure_contextual, host);
 *   aether_layout_set_text_measure_options(engine, AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
 *   aether_layout_set_font_metrics(engine, aether_text_host_font_metrics, host);
 *   aether_display_list_builder_set_contextual_text_measurer(builder, aether_text_host_measure_contextual, host);
 * El ancho devuelto no incluye letter-spacing (el motor lo suma). El alto y la
 * linea base siguen la regla de linea de Chrome que usa el host Direct2D:
 * A=round(ascent), D=round(descent), G=max(0,round(lineGap)); paso = line-height
 * usado, o A+D+G si es `normal` (used_line_height < 0); base = A + floor((paso-(A+D))/2). */
AETHER_API aether_text_metrics_t aether_text_host_measure_contextual(const char* text,
    const aether_computed_style_t* style, float used_line_height, float max_width, void* user_data);
/* Variante heredada (aether_text_measurer_fn): style->line_height es la
 * proyeccion plana y se lee como multiplicador de font-size, igual que el host
 * Direct2D heredado; si no es positivo se usa el espaciado natural. Preferir la
 * contextual, que recibe el line-height usado en px. */
AETHER_API aether_text_metrics_t aether_text_host_measure(const char* text,
    const aether_computed_style_t* style, float max_width, void* user_data);
AETHER_API aether_status_t aether_text_host_font_metrics(const aether_computed_style_t* style,
    aether_font_metrics_t* out, void* user_data);

/* Informe de un render general. El llamador pone size = sizeof(informe). */
typedef struct aether_surface_render_report_s {
    uint32_t size;
    uint32_t commands;        /* comandos de la lista */
    uint32_t text_commands;   /* DRAW_TEXT / sombras de texto resueltos a glifos */
    uint32_t glyphs;          /* glifos pintados */
    uint32_t missing_glyphs;  /* puntos de codigo sin glifo en ninguna fuente */
    uint32_t degraded;        /* comandos pintados con una aproximacion (solo modo tolerante) */
    uint32_t dropped;         /* comandos no pintados (solo modo tolerante) */
    uint32_t retries;         /* pasadas extra del modo tolerante */
    int32_t first_issue_index;/* indice en la lista del primer comando degradado, omitido o que fallo; -1 si ninguno */
    int32_t first_issue_tag;  /* su aether_paint_command_tag_t; -1 si ninguno */
} aether_surface_render_report_t;

/* Sin esta bandera el render es estricto: cualquier comando que no se pueda
 * pintar fielmente rechaza el frame entero y conserva el frame confirmado.
 * Con ella, lo no soportado se aproxima o se omite y se cuenta en el informe:
 * radios no uniformes -> radio minimo; borde con radio -> trazo uniforme o lados
 * rectos; sombra de caja con radio -> sombra rectangular; rotaciones, sesgos y
 * escalas distintas por eje -> escala uniforme de igual area alrededor de su punto
 * fijo (el contenido se queda en su sitio, sin girar); recorte redondeado anidado
 * -> rectangular;
 * sombra de texto con desenfoque, imagenes de fondo, backdrop-filter y la barra de
 * scroll -> omitidos; texto con gradiente -> color medio del gradiente. */
#define AETHER_SURFACE_RENDER_LENIENT UINT32_C(1)

/* Pinta con el rasterizador de referencia, pixel a pixel, en vez del rapido por
 * tramos. El resultado es identico byte a byte; solo es mas lento. Existe para
 * pruebas y diagnostico: si alguna vez difieren, el rapido tiene un fallo. */
#define AETHER_SURFACE_RENDER_REFERENCE UINT32_C(2)

/* Como aether_surface_render(), pero acepta la lista general del motor con
 * texto. `text_host` puede ser NULL (entonces el texto se rechaza, o se omite en
 * modo tolerante). `report` es opcional. Los gradientes lineales se interpolan en
 * sRGB premultiplicado. Los desplazamientos de scroll se pintan en su posicion
 * inicial (0,0): la lista publica no transporta el estado de scroll vivo.
 * Las escalas uniformes (transform: scale(1.02)) y la escala de dispositivo de
 * una superficie creada con aether_surface_create_scaled() se pintan de forma
 * exacta: se aplican a la geometria y al tamano de fuente antes de rasterizar.
 * Mismo contrato de hilo, limites y frame confirmado que aether_surface_render(). */
AETHER_API aether_status_t aether_surface_render_with_text(aether_surface_t surface,
    aether_display_list_t list, aether_text_host_t text_host, uint32_t flags,
    aether_surface_render_report_t* report);
#ifdef __cplusplus
}
#endif
#endif
