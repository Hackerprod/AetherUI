# Fuzzing del lector de fuentes (T3.9)

Las fuentes llegan del documento (`@font-face`) y son entrada no confiable.
Cinco objetivos cubren todo lo que el render propio lee de un archivo TrueType:

| Objetivo | Qué ejercita |
|---|---|
| `aether_fuzz_font_load` | directorio, `head`/`hhea`/`maxp`/`loca`, `cmap` (4, 12 y 14), `OS/2`/`post`, `kern` y `GPOS` |
| `aether_fuzz_glyph_outline` | glifos simples y compuestos (desplazamientos, matrices, `USE_MY_METRICS`, cajas) |
| `aether_fuzz_glyph_raster` | rasterizado del núcleo común a varios tamaños y fases, con y sin cursiva sintética |
| `aether_fuzz_text_host` | la cara entera por el host de la ruta general: alta, negrita y cursiva sintéticas, composición con kerning y reserva, máscaras |
| `aether_fuzz_text_shaping` | modelado OpenType propio (T7.1): `GDEF`, `GSUB`, `GPOS`, `kern`, normalización y marcas sin `GPOS`, en LTR y RTL con varias escrituras |

Cada objetivo deja pasar solo `std::bad_alloc`. Un fallo es una lectura fuera de
límites (ASan), un comportamiento indefinido (UBSan), una excepción que escapa o
una invariante rota (`AETHER_FUZZ_TRAP`, que es `__builtin_trap` en GCC y Clang y `std::abort` en MSVC).

## Ejecución corta (bateria, cualquier compilador)

Sin `AETHER_LIBFUZZER` los objetivos son ejecutables normales que repiten las
fuentes de `tests/fixtures/fonts` y 150 mutaciones deterministas de cada una
(`AETHER_FUZZ_MUTATIONS`). Están en ctest como `aether.fuzz-*` y entran en la
compilación con ASan y UBSan de la batería.

    aether_fuzz_glyph_raster native/tests/fixtures/fonts --mutaciones=2000 --semilla=7

## Ejecución larga (libFuzzer)

Hace falta clang con compiler-rt. Clang 18 de Ubuntu 24.04 se cae al compilar
`truetype_outline.cpp` (fallo del propio compilador en `tryCaptureVariable`, no
del código); clang 20 compila bien.

    CC=clang-20 CXX=clang++-20 cmake -S native -B build/fuzz \
        -DCMAKE_BUILD_TYPE=RelWithDebInfo -DAETHER_LIBFUZZER=ON
    cmake --build build/fuzz --target aether_fuzz_font_load aether_fuzz_glyph_outline \
        aether_fuzz_glyph_raster aether_fuzz_text_host
    mkdir corpus && cp native/tests/fixtures/fonts/*.ttf corpus/
    build/fuzz/aether_fuzz_glyph_outline corpus -max_len=800000 -rss_limit_mb=4096 -timeout=20

La aceptación del roadmap pide 24 horas acumuladas sin fallo por objetivo antes
de ampliar el lector a un formato nuevo (WOFF, GSUB/GPOS completos).
