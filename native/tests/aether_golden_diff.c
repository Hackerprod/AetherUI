/* Compara dos imagenes de referencia del render propio (roadmap T0.9).
 *
 * Uso: aether_golden_diff A.bmp B.bmp [--max-canal N --max-porcentaje P]
 *
 * Sin opciones aplica la politica exacta (backend de CPU). Con las dos opciones
 * aplica la tolerante: diferencia maxima por canal <= N y porcentaje de pixeles
 * distintos <= P. Devuelve 0 si pasa, 1 si no pasa y 2 si no puede leer.
 */
#include "golden_image.h"

int main(int argc, char** argv) {
    int max_channel = -1; double max_percent = -1;
    if (argc < 3) { fprintf(stderr, "uso: %s A.bmp B.bmp [--max-canal N --max-porcentaje P]\n", argv[0]); return 2; }
    for (int i = 3; i < argc; ++i) {
        if (!strcmp(argv[i], "--max-canal") && i + 1 < argc) max_channel = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--max-porcentaje") && i + 1 < argc) max_percent = atof(argv[++i]);
        else { fprintf(stderr, "argumento desconocido: %s\n", argv[i]); return 2; }
    }
    if ((max_channel < 0) != (max_percent < 0)) { fprintf(stderr, "la politica tolerante necesita --max-canal y --max-porcentaje\n"); return 2; }
    GoldenImage a, b;
    if (golden_read_bmp(argv[1], &a)) { fprintf(stderr, "no se puede leer %s\n", argv[1]); return 2; }
    if (golden_read_bmp(argv[2], &b)) { fprintf(stderr, "no se puede leer %s\n", argv[2]); golden_free(&a); return 2; }
    const GoldenMetrics m = golden_compare(&a, &b);
    int pass;
    if (m.size_mismatch) { printf("tamanos distintos: %dx%d frente a %dx%d\n", a.width, a.height, b.width, b.height); pass = 0; }
    else {
        printf("pixeles distintos: %llu de %llu (%.4f %%); diferencia maxima por canal: %d", (unsigned long long)m.distinct_pixels,
            (unsigned long long)m.total_pixels, golden_distinct_percent(&m), m.max_channel_difference);
        if (m.distinct_pixels) printf("; primero en (%d, %d)", m.first_x, m.first_y);
        printf("\n");
        pass = max_channel < 0 ? golden_passes_exact(&m) : golden_passes_tolerant(&m, max_channel, max_percent);
    }
    printf("politica %s: %s\n", max_channel < 0 ? "exacta" : "tolerante", pass ? "pasa" : "no pasa");
    golden_free(&a); golden_free(&b);
    return pass ? 0 : 1;
}
