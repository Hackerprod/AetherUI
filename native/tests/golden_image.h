/* Imagenes de referencia del render propio (roadmap T0.9).
 *
 * Formato: BMP de 32 bits sin compresion, filas de arriba abajo, con los bytes
 * BGRA premultiplicados tal como los entrega aether_surface_copy_frame. Solo se
 * lee lo que este mismo archivo escribe.
 *
 * Dos politicas de comparacion:
 *   - exacta: ningun byte distinto. Es la del backend de CPU, que es determinista.
 *   - tolerante: diferencia maxima por canal y porcentaje de pixeles distintos
 *     acotados. Es la prevista para backends de GPU. Aun no mide el error de
 *     cobertura en bordes que pide el roadmap.
 */
#ifndef AETHER_TESTS_GOLDEN_IMAGE_H
#define AETHER_TESTS_GOLDEN_IMAGE_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int32_t width, height; uint8_t* pixels; } GoldenImage; /* pixels: width*height*4, BGRA */
typedef struct { uint64_t distinct_pixels, total_pixels; int max_channel_difference; int32_t first_x, first_y; int size_mismatch; } GoldenMetrics;

static void golden_free(GoldenImage* image) { free(image->pixels); image->pixels = NULL; image->width = image->height = 0; }

static uint64_t golden_hash(int32_t width, int32_t height, const uint8_t* pixels) {
    uint64_t h = UINT64_C(1469598103934665603);
    const uint32_t dims[2] = {(uint32_t)width, (uint32_t)height};
    for (int d = 0; d < 2; ++d) for (int i = 0; i < 4; ++i) { h ^= (dims[d] >> (8 * i)) & 0xffu; h *= UINT64_C(1099511628211); }
    const size_t n = (size_t)width * (size_t)height * 4;
    for (size_t i = 0; i < n; ++i) { h ^= pixels[i]; h *= UINT64_C(1099511628211); }
    return h;
}

static void golden_put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t golden_get32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

/* Devuelve 0 si escribe el archivo completo. */
static int golden_write_bmp(const char* path, int32_t width, int32_t height, const uint8_t* pixels) {
    uint8_t header[54]; memset(header, 0, sizeof header);
    const uint32_t bytes = (uint32_t)width * (uint32_t)height * 4u;
    header[0] = 'B'; header[1] = 'M'; golden_put32(header + 2, 54u + bytes); golden_put32(header + 10, 54u);
    golden_put32(header + 14, 40u); golden_put32(header + 18, (uint32_t)width); golden_put32(header + 22, (uint32_t)-height);
    header[26] = 1; header[28] = 32; golden_put32(header + 34, bytes);
    FILE* f = fopen(path, "wb"); if (!f) return 1;
    const int bad = fwrite(header, 1, sizeof header, f) != sizeof header || fwrite(pixels, 1, bytes, f) != bytes;
    return (fclose(f) != 0) || bad;
}

/* Devuelve 0 si lee una imagen valida; 1 si el archivo no existe; 2 si no es un BMP de los nuestros. */
static int golden_read_bmp(const char* path, GoldenImage* out) {
    uint8_t header[54]; memset(out, 0, sizeof *out);
    FILE* f = fopen(path, "rb"); if (!f) return 1;
    int result = 2;
    if (fread(header, 1, sizeof header, f) == sizeof header && header[0] == 'B' && header[1] == 'M' && golden_get32(header + 10) == 54u
        && golden_get32(header + 14) == 40u && header[26] == 1 && header[28] == 32 && golden_get32(header + 30) == 0u) {
        const int32_t width = (int32_t)golden_get32(header + 18), height = -(int32_t)golden_get32(header + 22);
        if (width > 0 && height > 0 && width <= 8192 && height <= 8192) {
            const size_t bytes = (size_t)width * (size_t)height * 4;
            uint8_t* pixels = (uint8_t*)malloc(bytes);
            if (pixels && fread(pixels, 1, bytes, f) == bytes && fgetc(f) == EOF) { out->width = width; out->height = height; out->pixels = pixels; result = 0; }
            else free(pixels);
        }
    }
    fclose(f); return result;
}

static GoldenMetrics golden_compare(const GoldenImage* a, const GoldenImage* b) {
    GoldenMetrics m; memset(&m, 0, sizeof m); m.first_x = m.first_y = -1;
    if (a->width != b->width || a->height != b->height) { m.size_mismatch = 1; return m; }
    m.total_pixels = (uint64_t)a->width * (uint64_t)a->height;
    for (int32_t y = 0; y < a->height; ++y) for (int32_t x = 0; x < a->width; ++x) {
        const uint8_t* pa = a->pixels + ((size_t)y * (size_t)a->width + (size_t)x) * 4;
        const uint8_t* pb = b->pixels + ((size_t)y * (size_t)a->width + (size_t)x) * 4;
        int worst = 0;
        for (int c = 0; c < 4; ++c) { const int d = pa[c] > pb[c] ? pa[c] - pb[c] : pb[c] - pa[c]; if (d > worst) worst = d; }
        if (worst) { if (!m.distinct_pixels) { m.first_x = x; m.first_y = y; } ++m.distinct_pixels; if (worst > m.max_channel_difference) m.max_channel_difference = worst; }
    }
    return m;
}

static double golden_distinct_percent(const GoldenMetrics* m) { return m->total_pixels ? 100.0 * (double)m->distinct_pixels / (double)m->total_pixels : 0.0; }
static int golden_passes_exact(const GoldenMetrics* m) { return !m->size_mismatch && m->distinct_pixels == 0; }
static int golden_passes_tolerant(const GoldenMetrics* m, int max_channel_difference, double max_distinct_percent) {
    return !m->size_mismatch && m->max_channel_difference <= max_channel_difference && golden_distinct_percent(m) <= max_distinct_percent;
}
#endif
