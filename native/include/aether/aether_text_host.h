#ifndef AETHER_TEXT_HOST_H
#define AETHER_TEXT_HOST_H
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#ifdef __cplusplus
extern "C" {
#endif
/* EXPERIMENTAL. Esta cabecera no forma parte de la ABI estable de AetherUI.
 * Sus funciones, estructuras y constantes pueden cambiar o desaparecer sin
 * subir la version mayor: el host de texto se sustituira por el gestor de
 * recursos compartido por CPU y GPU, y aether_surface_render_with_text() por
 * las opciones de superficie (docs/render-nativo-roadmap.md, T0.5, T1.6, T1.7).
 * Un consumidor debe comprobar AETHER_TEXT_HOST_API_EXPERIMENTAL al compilar
 * y fijar la version exacta de la biblioteca con la que se probo. */
#define AETHER_TEXT_HOST_API_EXPERIMENTAL 1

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
 *   - Texto LTR, un glifo por punto de codigo. Sin ligaduras ni bidi. Kerning
 *     (kern y GPOS pares) opcional, apagado por defecto.
 *   - Reserva por caracter: resto de la lista CSS, cadena del anfitrion y, al
 *     final, todas las caras en orden de registro.
 *   - Cursiva y oblicua (ABI 0.51): el comando trae font_style; la cara se
 *     elige con el algoritmo de CSS Fonts 4 y, si la familia no tiene ninguna,
 *     se sintetiza una oblicua de 14 grados. La medida del layout sigue siendo
 *     la de estilo normal (aether_computed_style_t no trae font-style).
 *   - Decoraciones (ABI 0.51): subrayado, linea superior y tachado, solidos,
 *     dobles, punteados o discontinuos. Ondulado se rechaza.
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
/* ABI 0.51. Como aether_text_host_add_font, con el estilo CSS de la cara:
 * -1 = el que declara la propia fuente (OS/2 fsSelection y head.macStyle),
 * o AETHER_FONT_FACE_STYLE_NORMAL / _ITALIC / _OBLIQUE para fijarlo (como el
 * descriptor font-style de @font-face). Otro valor: AETHER_ERROR_INVALID_ARGUMENT.
 * aether_text_host_add_font equivale a style = -1. */
AETHER_API aether_status_t aether_text_host_add_font_ex(aether_text_host_t host,
    const char* family, int32_t weight, int32_t style, const uint8_t* bytes, size_t size);
/* ABI 0.51. Activa o apaga el kerning de las tablas kern y GPOS (pares) al
 * medir y al pintar. Apagado por defecto, para que medir y pintar den lo mismo
 * que antes de 0.51. Vacia las lineas ya colocadas. */
AETHER_API aether_status_t aether_text_host_set_kerning(aether_text_host_t host, aether_bool_t enabled);
/* ABI 0.53 (render propio, T7.1-T7.3). Activa o apaga el modelado OpenType
 * propio al medir y al pintar: sustituciones GSUB (ligaduras, formas
 * contextuales y de union del arabe y el siriaco, composicion de marcas),
 * posicionamiento GPOS (pares y clases, marcas, cursivo) o la tabla kern, mas la
 * bidireccionalidad de Unicode (UAX #9) dentro de cada linea. Escrituras con
 * modelador propio: arabe, siriaco, hebreo, tailandes y lao; el resto usa el
 * modelador comun. El kerning sigue a aether_text_host_set_kerning. Apagado por
 * defecto, para que medir y pintar den lo mismo que antes de 0.53. Vacia las
 * lineas ya colocadas. */
AETHER_API aether_status_t aether_text_host_set_shaping(aether_text_host_t host, aether_bool_t enabled);
/* ABI 0.53. Direccion base del parrafo con la que se ordena cada linea cuando
 * el modelado esta activo (sin el no se reordena nada). El anfitrion recibe
 * cada comando de texto por separado, y hoy el motor emite uno por palabra y
 * coloca las palabras el mismo en orden logico: esto decide el orden visual
 * dentro de un comando (una palabra con letras de las dos direcciones), no el
 * de las palabras de la linea, ni su alineacion ni el corte. Por defecto
 * AETHER_TEXT_DIRECTION_LTR. AETHER_TEXT_DIRECTION_AUTO toma la del primer
 * caracter fuerte de cada linea (UAX #9, P2-P3), o izquierda a derecha si no
 * hay. Otro valor: AETHER_ERROR_INVALID_ARGUMENT. Vacia las lineas ya
 * colocadas. */
#define AETHER_TEXT_DIRECTION_LTR  INT32_C(0)
#define AETHER_TEXT_DIRECTION_RTL  INT32_C(1)
#define AETHER_TEXT_DIRECTION_AUTO INT32_C(2)
AETHER_API aether_status_t aether_text_host_set_base_direction(aether_text_host_t host, int32_t direction);
/* ABI 0.51. Cadena de reserva del anfitrion: familias (o alias) que se prueban,
 * en este orden, para un caracter que no tiene ninguna familia de la lista CSS.
 * Sustituye la cadena anterior; count = 0 la vacia. Las familias que no esten
 * registradas se ignoran al buscar. */
AETHER_API aether_status_t aether_text_host_set_fallback_families(aether_text_host_t host,
    const char* const* families, size_t count);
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

/* Motivo estable por el que un comando se rechazo (modo normal) o se pinto
 * distinto de lo pedido (modo diagnostico). Los valores no se reutilizan. */
typedef enum aether_surface_render_reason_e {
    AETHER_RENDER_REASON_NONE = 0,
    AETHER_RENDER_REASON_OTHER = 1,              /* estado generico del rasterizador */
    AETHER_RENDER_REASON_INVALID_PAYLOAD = 2,
    AETHER_RENDER_REASON_LIMIT = 3,              /* limite de comandos, bytes o trabajo */
    AETHER_RENDER_REASON_GEOMETRY_RANGE = 4,     /* geometria fuera del rango admitido */
    AETHER_RENDER_REASON_TEXT_NOT_RESOLVED = 10, /* sin host, sin fuente o tamano no admitido */
    AETHER_RENDER_REASON_TEXT_INVALID_UTF8 = 11,
    AETHER_RENDER_REASON_TEXT_GRADIENT = 12,     /* DRAW_TEXT_GRADIENT con menos de 2 paradas o mas de 64 */
    AETHER_RENDER_REASON_TEXT_SHADOW_BLUR = 13,  /* sombra de texto con extension, inset o desenfoque mayor de 8192 px */
    AETHER_RENDER_REASON_TEXT_DECORATION = 14,   /* ABI 0.51: decoracion ondulada (diagnostico: recta) */
    AETHER_RENDER_REASON_NONUNIFORM_RADII = 20,  /* radios distintos por esquina o elipticos */
    AETHER_RENDER_REASON_BORDER_ROUNDED = 21,    /* lados de borde con radio que no forman un trazo uniforme */
    AETHER_RENDER_REASON_BORDER_STYLE = 22,      /* estilo distinto de solid y dashed */
    AETHER_RENDER_REASON_STROKE_DEGENERATE = 23,
    AETHER_RENDER_REASON_ROUNDED_CLIP = 24,      /* recorte redondeado que el rasterizador no admite ahi */
    AETHER_RENDER_REASON_BOX_SHADOW_INSET = 30,
    AETHER_RENDER_REASON_BOX_SHADOW_ROUNDED = 31,
    AETHER_RENDER_REASON_BOX_SHADOW_RANGE = 32,  /* desenfoque, extension o desplazamiento fuera de rango */
    AETHER_RENDER_REASON_GRADIENT_STOPS = 40,
    AETHER_RENDER_REASON_TRANSFORM = 50,         /* rotacion, sesgo o escala distinta por eje */
    AETHER_RENDER_REASON_BACKGROUND_IMAGE = 60,
    AETHER_RENDER_REASON_BACKDROP_FILTER = 61,   /* dentro de un giro, un sesgo o una escala distinta por eje */
    AETHER_RENDER_REASON_SCROLLBAR_CHROME = 62
} aether_surface_render_reason_t;
typedef enum aether_surface_render_action_e {
    AETHER_RENDER_ACTION_REJECTED = 1,     /* el frame entero se rechazo por este comando */
    AETHER_RENDER_ACTION_APPROXIMATED = 2, /* solo diagnostico: pintado distinto de lo pedido */
    AETHER_RENDER_ACTION_OMITTED = 3       /* solo diagnostico: no pintado */
} aether_surface_render_action_t;
typedef struct aether_surface_render_issue_s {
    int32_t command_index;  /* indice en la lista publica */
    int32_t command_tag;    /* aether_paint_command_tag_t */
    uint32_t reason;        /* aether_surface_render_reason_t */
    uint32_t action;        /* aether_surface_render_action_t */
} aether_surface_render_issue_t;

/* Informe de un render general. El llamador pone size = sizeof(informe) y, si
 * quiere la lista de incidencias, `issues` e `issue_capacity`. */
typedef struct aether_surface_render_report_s {
    uint32_t size;
    uint32_t commands;        /* comandos de la lista */
    uint32_t text_commands;   /* DRAW_TEXT / sombras de texto resueltos a glifos */
    uint32_t glyphs;          /* glifos pintados */
    uint32_t missing_glyphs;  /* puntos de codigo sin glifo en ninguna fuente */
    uint32_t degraded;        /* comandos aproximados (solo modo diagnostico) */
    uint32_t dropped;         /* comandos omitidos (solo modo diagnostico) */
    uint32_t retries;         /* pasadas extra del modo diagnostico */
    int32_t first_issue_index;/* indice en la lista del primer comando aproximado, omitido o rechazado; -1 si ninguno */
    int32_t first_issue_tag;  /* su aether_paint_command_tag_t; -1 si ninguno */
    uint32_t first_issue_reason; /* su aether_surface_render_reason_t; NONE si ninguno */
    uint32_t issue_count;     /* salida: incidencias encontradas (puede superar issue_capacity) */
    uint32_t issue_capacity;  /* entrada: elementos disponibles en `issues` */
    aether_surface_render_issue_t* issues; /* entrada: destino opcional; se escriben min(count, capacity) */
    uint64_t raster_work;     /* salida: unidades cobradas al presupuesto de trabajo del rasterizador en la ultima pasada; no depende de AETHER_SURFACE_RENDER_REFERENCE */
} aether_surface_render_report_t;

/* Modo normal (sin banderas): estricto. Cualquier comando que no se pueda pintar
 * fielmente rechaza el frame entero, conserva el frame confirmado y deja en el
 * informe el comando y su motivo. Es el unico modo de produccion: nunca devuelve
 * AETHER_OK con algo pintado distinto de lo pedido.
 *
 * AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE es una herramienta de diagnostico,
 * no un modo de produccion: pinta lo que puede para ver cuanto falta. Lo que no
 * sabe pintar lo aproxima o lo omite, y el frame resultante NO es fiel. Exige un
 * informe (sin el devuelve AETHER_ERROR_INVALID_ARGUMENT), y el informe cuenta y
 * enumera cada comando afectado con su motivo. Aproximaciones: radios no
 * uniformes -> radio minimo; borde con radio -> trazo uniforme o lados rectos;
 * sombra de caja con radio -> rectangular; recorte redondeado no
 * admitido -> rectangular; decoracion
 * ondulada -> recta. Omisiones: sombra
 * de texto con extension o inset, texto con un degradado no admitido, imagenes de fondo sin pixeles en el almacen,
 * backdrop-filter dentro de
 * un giro o de una escala distinta por eje, y barra de scroll. */
#define AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE UINT32_C(1)

/* Pinta con el rasterizador de referencia, pixel a pixel, en vez del rapido por
 * tramos. El resultado es identico byte a byte; solo es mas lento. Existe para
 * pruebas y diagnostico: si alguna vez difieren, el rapido tiene un fallo. */
#define AETHER_SURFACE_RENDER_REFERENCE UINT32_C(2)

/* Como aether_surface_render(), pero acepta la lista general del motor con
 * texto. `text_host` puede ser NULL (entonces el texto se rechaza, o se omite en
 * modo diagnostico). `report` es opcional. Los gradientes lineales se interpolan en
 * sRGB premultiplicado. Los desplazamientos de scroll se pintan en su posicion
 * inicial (0,0): la lista publica no transporta el estado de scroll vivo.
 * Las escalas uniformes (transform: scale(1.02)) y la escala de dispositivo de
 * una superficie creada con aether_surface_create_scaled() se pintan de forma
 * exacta: se aplican a la geometria y al tamano de fuente antes de rasterizar.
 * Giros, sesgos, escalas distintas por eje y matrices afines (T4.1) se pintan
 * en una capa local y se remuestrean con filtro bilineal; los giros de 90, 180
 * y 270 grados y los reflejos se copian sin remuestrear. Sin almacen de
 * imagenes, DRAW_BACKGROUND_IMAGE se rechaza: use
 * aether_surface_render_with_images().
 * Mismo contrato de hilo, limites y frame confirmado que aether_surface_render(). */
AETHER_API aether_status_t aether_surface_render_with_text(aether_surface_t surface,
    aether_display_list_t list, aether_text_host_t text_host, uint32_t flags,
    aether_surface_render_report_t* report);

/* -- Almacen de imagenes (T4.6) -------------------------------------------
 *
 * Pixeles de las imagenes que pinta la ruta general. Cada DRAW_BACKGROUND_IMAGE
 * (fondos CSS e <img>) busca su `source` en el almacen con la cadena exacta,
 * sin normalizar ("hero.png" y "./hero.png" son entradas distintas). Sin
 * almacen, o sin la fuente en el, el comando se rechaza (modo diagnostico: se
 * omite) con AETHER_RENDER_REASON_BACKGROUND_IMAGE.
 *
 * El layout necesita el tamano intrinseco de cada imagen: pase
 * aether_image_store_dimensions con user_data = almacen a
 * aether_display_list_builder_set_image_dimensions_callback().
 *
 * Limites: como mucho 8192 px por lado y 16 MiB de pixeles por imagen; los
 * bytes codificados, como mucho 64 MiB. Formatos: los de aether_image_decode().
 *
 * Hilo: anadir, quitar y destruir no pueden solaparse con ningun render ni
 * callback de dimensiones que use el almacen. Varios renders (de superficies
 * distintas, en hilos distintos) pueden leer el mismo almacen a la vez.
 * Cambiar o quitar una entrada es seguro entre cuadros: lo ya preparado
 * conserva su copia, y el cuadro siguiente usa los pixeles nuevos. */
#define AETHER_IMAGE_STORE_API_EXPERIMENTAL 1
typedef struct aether_image_store_s* aether_image_store_t;

AETHER_API aether_status_t aether_image_store_create(aether_image_store_t* out_store);
/* NULL se acepta y no hace nada. */
AETHER_API aether_status_t aether_image_store_destroy(aether_image_store_t store);

/* Decodifica `bytes` y guarda el resultado con la clave `source` (cadena C no
 * vacia), sustituyendo la entrada anterior con esa clave. PARSE_FAILED si no
 * decodifica, LIMIT_EXCEEDED si excede los limites; en ambos casos la entrada
 * anterior se conserva. */
AETHER_API aether_status_t aether_image_store_add(aether_image_store_t store,
    const char* source, const uint8_t* bytes, size_t byte_count);

/* Como aether_image_store_add(), pero con pixeles ya decodificados: BGRA8 con
 * alfa premultiplicado, filas de arriba abajo, `stride` bytes por fila
 * (>= width * 4). Se copian. INVALID_ARGUMENT si algun canal de color supera
 * su alfa (pixeles no premultiplicados). */
AETHER_API aether_status_t aether_image_store_add_pixels(aether_image_store_t store,
    const char* source, int32_t width, int32_t height, const uint8_t* pixels, size_t stride);

/* AETHER_OK si la quito; AETHER_ERROR_INVALID_ARGUMENT si no habia entrada. */
AETHER_API aether_status_t aether_image_store_remove(aether_image_store_t store, const char* source);

/* Numero de entradas. 0 si store es NULL. */
AETHER_API size_t aether_image_store_count(aether_image_store_t store);

/* Adaptador aether_image_dimensions_fn: user_data es el aether_image_store_t.
 * Devuelve el tamano en pixeles de la imagen guardada con esa fuente. */
AETHER_API aether_bool_t aether_image_store_dimensions(const char* source,
    aether_sizef* out_size, void* user_data);

/* aether_surface_render_with_text() con imagenes: identica en todo lo demas.
 * `images` puede ser NULL (entonces se comporta exactamente igual que
 * aether_surface_render_with_text()). */
AETHER_API aether_status_t aether_surface_render_with_images(aether_surface_t surface,
    aether_display_list_t list, aether_text_host_t text_host, aether_image_store_t images,
    uint32_t flags, aether_surface_render_report_t* report);
#ifdef __cplusplus
}
#endif
#endif
