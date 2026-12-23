#ifndef AETHER_GPU_SURFACE_H
#define AETHER_GPU_SURFACE_H
/* Superficie con GPU del render propio (T6.16, ABI 0.54).
 *
 * Pinta una lista de la ruta general (la misma entrada que
 * aether_surface_render_with_images) en una ventana del sistema y la
 * presenta. Cada cuadro intenta primero el backend de GPU (Direct3D 11 en
 * Windows); si la GPU no sabe pintar algo del cuadro, ese cuadro entero lo
 * pinta el render de CPU y se sube a la ventana. La imagen es la misma en los
 * dos caminos, como mucho a 1/255 por canal.
 *
 * Solo hay implementación en Windows con el núcleo compilado con
 * AETHER_GPU_D3D11; en el resto, aether_gpu_surface_create devuelve
 * AETHER_ERROR_UNSUPPORTED. Hilo propietario, como aether_surface_t: crear,
 * cambiar de tamaño, pintar y destruir en el hilo que la creó, el mismo que
 * usa la ventana. La ventana tiene que vivir más que la superficie.
 */
#include "aether.h"
#include "aether_text_host.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct aether_gpu_surface_s* aether_gpu_surface_t;

/* Opciones de creación (bits). */
#define AETHER_GPU_SURFACE_VSYNC     1u  /* presenta con el refresco; sin él, inmediato (con tearing si el sistema lo admite) */
#define AETHER_GPU_SURFACE_CPU_ONLY  2u  /* no usa la GPU para pintar: todo por la CPU, para comparar */
#define AETHER_GPU_SURFACE_WARP      4u  /* rasterizador por software de Windows en vez de la GPU */

/* Camino que pintó el último cuadro. */
#define AETHER_GPU_SURFACE_PATH_NONE 0u
#define AETHER_GPU_SURFACE_PATH_GPU  1u
#define AETHER_GPU_SURFACE_PATH_CPU  2u

/* Informe de un cuadro. Poner size = sizeof(aether_gpu_surface_report_t). */
typedef struct aether_gpu_surface_report_s {
    uint32_t size;
    uint32_t path;              /* AETHER_GPU_SURFACE_PATH_* */
    uint32_t gpu_refusal;       /* por qué cayó a la CPU (0 si pintó la GPU o se pidió CPU_ONLY) */
    int32_t  gpu_refused_index; /* comando de la lista que la GPU no sabe pintar, o -1 */
    uint64_t gpu_frames;        /* cuadros pintados por la GPU desde la creación */
    uint64_t cpu_frames;        /* cuadros pintados por la CPU desde la creación */
    aether_surface_render_report_t* render; /* opcional: el informe de la ruta general */
} aether_gpu_surface_report_t;

/* Motivos de gpu_refusal (estables). */
#define AETHER_GPU_REFUSAL_NONE        0u
#define AETHER_GPU_REFUSAL_UNSUPPORTED 1u  /* algo del cuadro que la GPU aún no pinta */
#define AETHER_GPU_REFUSAL_DEVICE      2u  /* no hay dispositivo o se perdió; se recrea en el cuadro siguiente */
#define AETHER_GPU_REFUSAL_LIMIT       3u  /* el cuadro pasa de los límites de la GPU */

AETHER_API size_t aether_gpu_surface_report_size(void);

/* native_window: HWND en Windows. css_width, css_height y scale_quarters
 * como en aether_surface_create_scaled (4, 5, 6 u 8). */
AETHER_API aether_status_t aether_gpu_surface_create(void* native_window, int32_t css_width, int32_t css_height,
    uint32_t scale_quarters, uint32_t flags, aether_gpu_surface_t* out_surface);
AETHER_API aether_status_t aether_gpu_surface_destroy(aether_gpu_surface_t surface);
/* Mismas reglas que aether_surface_resize; 0 suspende el pintado. */
AETHER_API aether_status_t aether_gpu_surface_resize(aether_gpu_surface_t surface, int32_t css_width, int32_t css_height);
/* Pinta y presenta. text_host e images pueden ser NULL, como en
 * aether_surface_render_with_images. flags es 0 (estricto: un comando que no
 * se puede pintar rechaza el cuadro entero) o AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE
 * (aether_text_host.h): lo que no se puede pintar se aproxima o se omite y el
 * resto del cuadro se pinta; exige report con su informe render, que cuenta y
 * enumera cada comando afectado con su motivo. Un fallo de la ruta
 * general (preparación o CPU) se devuelve como allí y no presenta nada.
 * Un cuadro igual al último que pintó la GPU (misma lista, mismo tamaño y
 * mismas fuentes) no se vuelve a pintar ni a presentar: la ventana ya lo
 * muestra; cuenta como cuadro de GPU y vuelve enseguida, también con VSYNC. */
AETHER_API aether_status_t aether_gpu_surface_render(aether_gpu_surface_t surface, aether_display_list_t list,
    aether_text_host_t text_host, aether_image_store_t images, uint32_t flags, aether_gpu_surface_report_t* report);

#ifdef __cplusplus
}
#endif
#endif
