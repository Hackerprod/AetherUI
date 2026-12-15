# Benchmark del render propio

Herramienta de la tarea T0.7 del roadmap (`docs/render-nativo-roadmap.md`). Mide solo el render propio por la ABI pública; no mide Direct2D ni Cairo, que no se pueden ejecutar desde el núcleo.

## Qué mide

`aether_native_surface_render_benchmark` construye diecinueve escenas con el motor real (estilo, layout y display list) y las pinta en 720p, 1080p y 4K (1920×1080 CSS a escala 2). Por cada escena y tamaño escribe en JSON:

- tiempo de estilo, layout y construcción de la lista, una vez;
- primer cuadro en frío;
- P50, P95, P99, mínimo, máximo y media de los cuadros siguientes, tras un calentamiento;
- P50 de copiar el cuadro al llamante;
- trabajo cobrado al presupuesto del rasterizador y glifos pintados;
- una suma de control de la imagen y si la imagen llena el cuadro;
- memoria residente y pico del proceso (solo Linux; en otros sistemas vale -1).

Las escenas son: `planos` (cajas de color), `sombras` (cajas con sombra desenfocada), `interfaz` (interfaz simple con texto), `panel` (radios, trazos, bordes por lado, degradados y texto), `texto` (texto abundante) y `escala` (texto que cambia de tamaño en cada cuadro). En `escala` cada cuadro pinta una lista nueva, reconstruida fuera del tiempo medido, con el siguiente de 320 tamaños distintos (de 8 a 47,875 px en pasos de 0,125 px, en un orden que los recorre todos antes de repetir); mide lo que cuesta un tamaño que la caché de glifos no tiene. Las tres escenas `dano_*` son la de `interfaz` con un solo cambio por cuadro, también reconstruida fuera del tiempo: `dano_menu` cambia el ancho de un elemento del menú lateral, `dano_cabecera` mueve el título de la cabecera y `dano_total` cambia el color de fondo de toda la página; miden el repintado parcial frente al repintado entero. `radios` y `radios_esquina` son las cajas de `planos` con radio uniforme y con radios distintos por esquina y elípticos; miden lo que cuesta cada forma. `degradados_radio` y `degradados_esquina` son esas mismas cajas, y las mismas dos formas, rellenas con degradados lineales. `bordes_radio` y `bordes_esquina` les ponen un borde de 2 px de un color. `bordes_lados` y `bordes_lados_esquina` ponen bordes de color y grosor distintos por lado en logo, menú y tarjetas, con esquinas rectas o con radios por esquina; `bordes_lados_todas` y `bordes_lados_todas_esquina`, en las cinco clases de caja. Una escena rechazada no se mide: se anota su código y su motivo.

El mismo archivo fuente compila contra una biblioteca sin host de texto (por ejemplo `main` en 2f920fb). En ese caso mide `aether_surface_render` y omite las escenas con texto.

## Cómo se ejecuta

```
cmake -S native -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target aether_native_surface_render_benchmark
build/aether_native_surface_render_benchmark \
    native/tests/fixtures/fonts/DejaVuSans.ttf native/tests/fixtures/fonts/DejaVuSans-Bold.ttf \
    --commit $(git rev-parse --short HEAD) > pasada-1.json
```

Opciones: `--frames N` (200), `--warmup N` (10), `--scene nombre`, `--size 720p|1080p|4k`, `--reference` (rasterizado píxel a píxel del oráculo) y `--commit etiqueta`.

Para comparar dos salidas:

```
python3 native/scripts/bench_compare.py pasada-1.json pasada-2.json
```

Devuelve 1 si alguna medida comparable difiere más del 5 % en P50 (`--limite` lo cambia). No compara una medida si una de las partes no pintó la escena o no llenó el cuadro.

CTest ejecuta una pasada mínima (`aether.native-surface-render-benchmark-smoke`, 2 cuadros en 720p) para que la herramienta no se rompa sin que nadie lo vea. Esa prueba no comprueba tiempos.

## Línea base guardada

`baselines/` contiene dos pasadas de la rama `render-nativo` en c9e3cdd y dos de `main` en 2f920fb, intercaladas, con el mismo fuente del benchmark, Release, GCC 13.3, un núcleo fijado con `taskset`, en una máquina virtual compartida con un Xeon a 2,30 GHz. P50 en milisegundos, pasada 1 / pasada 2:

| Escena | Tamaño | `main` 2f920fb | Rama c9e3cdd |
|---|---|---|---|
| planos | 720p | 29,55 / 29,57 | 0,96 / 0,56 |
| planos | 1080p | 68,52 / 67,80 | 2,14 / 1,22 |
| planos | 4k | 75,41 / 73,71 (solo un cuarto del cuadro) | 9,10 / 5,57 |
| sombras | 720p | 48,96 / 48,37 | 4,70 / 4,21 |
| sombras | 1080p | 107,64 / 107,26 | 8,59 / 7,51 |
| sombras | 4k | 112,39 / 115,34 (solo un cuarto del cuadro) | 33,16 / 39,76 |
| interfaz | 720p | no pinta texto | 1,58 / 1,56 |
| interfaz | 1080p | no pinta texto | 2,75 / 2,79 |
| interfaz | 4k | no pinta texto | 11,15 / 7,57 |
| panel | 720p | no pinta texto | 5,03 / 4,79 |
| panel | 1080p | no pinta texto | 6,67 / 6,17 |
| panel | 4k | no pinta texto | rechazada (`LIMIT`) |
| texto | 720p | no pinta texto | 2,77 / 2,75 |
| texto | 1080p | no pinta texto | 4,13 / 4,11 |
| texto | 4k | no pinta texto | 11,71 / 12,25 |

P95, P99, primer cuadro, copia y memoria están en los archivos JSON.

## Cómo leer estos números

1. **La línea base no cumple todavía el criterio de repetibilidad de T0.7.** Dos pasadas de `main` difieren menos del 3 %, pero en la rama nueve de catorce medidas difieren más del 5 % y las escenas de cajas planas llegan al 75 %. En diez procesos seguidos la escena `planos` en 720p dio P50 entre 0,55 y 1,09 ms. Las escenas rápidas de la rama están limitadas por el ancho de banda de memoria, que en una máquina virtual compartida depende de los vecinos; `main` es cálculo por píxel y apenas lo nota. La línea base definitiva hay que tomarla en una máquina dedicada.
2. **La diferencia entre `main` y la rama sí queda fuera del ruido** en las cuatro medidas comparables: entre 30 y 56 veces en cajas planas y entre 10 y 14 veces en sombras, en 720p y 1080p.
3. **En 4K `main` no es comparable.** La ruta general de `main` ignora la escala de pantalla y pinta solo un cuarto del cuadro, así que su tiempo en 4K es el de 1080p. La rama llena el cuadro.
4. **La escena `panel` se rechazaba en 4K con motivo `LIMIT`** (resuelto el 15 dic, decimoctava medida). En 1080p cobra 21 millones de unidades de trabajo y el tope por cuadro es de 50 millones, así que al cuadruplicar los píxeles lo supera. El rechazo es correcto según el contrato actual, pero un panel corriente en 4K tiene que pintarse: queda para T1.3, T2.8 y T4.13.
5. **Frente a 60 y 120 FPS** (16,6 y 8,3 ms por cuadro, pintando el cuadro completo en un hilo): en 1080p todas las escenas de la rama quedan por debajo de 16,6 ms y solo `sombras` (7,5 a 8,6 ms) roza el límite de 120 FPS; en 4K, `sombras` (33 a 40 ms) no llega a 60 FPS y `texto` (unos 12 ms) no llega a 120 FPS. A esto hay que sumar la copia del cuadro, de 5 a 10 ms en 4K.
6. Ninguna de estas cifras sirve para declarar una mejora con una sola escena ni con una sola pasada.

## Instrucciones por cuadro

En esta máquina el tiempo de reloj varía demasiado para ver diferencias de pocos puntos. Para comparar dos compilaciones del mismo código está `native/scripts/bench_instructions.py`: ejecuta el benchmark bajo callgrind (valgrind) con N y con 3N cuadros y divide la diferencia por 2N. Así quedan fuera la carga de fuentes, el primer cuadro y el calentamiento. Dos pasadas del mismo ejecutable dan la misma cifra con una diferencia de menos de 10 instrucciones por cuadro.

```
python3 native/scripts/bench_instructions.py BASE/aether_native_surface_render_benchmark NUEVO/aether_native_surface_render_benchmark --fonts native/tests/fixtures/fonts --frames 10
```

Cuenta instrucciones, no tiempo: no ve fallos de caché, ancho de banda de memoria ni coste de reservar memoria fuera de la CPU. Sirve para decidir si un cambio añade trabajo; el criterio de aceptación en P50 se sigue midiendo en tiempo, en un equipo estable. Es una herramienta de desarrollo: el render no depende de valgrind.

Primera medida, 1080p, plan desde eventos frente a plan desde el cuadro resuelto (`AETHER_RESOLVED_PLAN`, T1.2 paso 3), commit cb69660, GCC 13.3:

| Escena | Eventos (instr./cuadro) | Cuadro resuelto (instr./cuadro) | Diferencia |
| --- | --- | --- | --- |
| planos | 20.100.888 | 20.116.870 | +0,08 % |
| sombras | 113.862.299 | 113.882.757 | +0,02 % |
| interfaz | 24.704.556 | 24.884.437 | +0,73 % |
| panel | 89.862.118 | 90.049.354 | +0,21 % |
| texto | 51.150.390 | 52.614.267 | +2,86 % |

Segunda medida, 1080p, antes y después de reutilizar el buffer del cuadro (T2.1), commit base 8a590b3, GCC 13.3:

| Escena | Antes (instr./cuadro) | Después (instr./cuadro) | Diferencia |
| --- | --- | --- | --- |
| planos | 20.100.888 | 11.805.223 | -41,27 % |
| sombras | 113.862.299 | 105.564.984 | -7,29 % |
| interfaz | 24.704.556 | 16.405.948 | -33,59 % |
| panel | 89.862.118 | 81.569.867 | -9,23 % |
| texto | 51.150.390 | 42.861.334 | -16,21 % |

Las cinco escenas pierden la misma cantidad, unos 8,3 millones de instrucciones: el borrado de cuadro completo que hacía la reserva de memoria a cero. En tiempo de reloj, en esta máquina compartida (tres pasadas alternadas, un núcleo fijo), el P50 baja en 8 de 9 medidas, y el P99 baja a 4K en `planos` (7,3 a 6,2 ms), `interfaz` (22,7 a 7,1 ms) y `texto` (20,0 a 15,4 ms), mientras que en `sombras` cambia de signo entre pasadas. `panel` se rechaza a 4K. La memoria residente sube un cuadro, porque el almacén guarda el buffer de reserva.

Tercera medida, 1080p, conservar la memoria de trabajo de la colocación de texto (T2.3, primer paso), commit base 6fb887e: `texto` 42.854.375 a 40.222.403 instrucciones por cuadro (-6,14 %), `interfaz` -1,65 %, `panel` -0,33 %, `planos` y `sombras` sin cambio. Reservas de memoria por cuadro en `texto`: de 16.052 a 3.909.

Cuarta medida, 1080p, tabla plana de máscaras en el núcleo (T2.3, segundo paso), frente al primer paso: `interfaz` 16.133.889 a 16.038.775 instrucciones por cuadro (-0,59 %), `panel` -0,12 %, `texto` 40.222.403 a 40.297.912 (+0,19 %), `planos` y `sombras` igual. Reservas de memoria por cuadro: `interfaz` de 922 a 686, `texto` de 3.909 a 3.789.

Quinta medida, 1080p, líneas de texto colocadas conservadas entre cuadros (T2.3, tercer paso), frente al segundo paso: `texto` 40.297.912 a 36.527.870 instrucciones por cuadro (-9,36 %), `interfaz` 16.038.775 a 15.681.407 (-2,23 %), `panel` -0,45 %, `planos` y `sombras` igual. Reservas de memoria por cuadro: `texto` de 3.789 a 247, `interfaz` de 686 a 348. El benchmark repite el mismo cuadro, que es el caso favorable a esta caché: con texto que cambia en cada cuadro, cada línea nueva cuesta lo del segundo paso más construir su clave y guardar su entrada (unas cuatro reservas más por línea). Ese caso no está medido: el benchmark no tiene una escena con texto cambiante.

Sexta medida, 1080p, conjunto de máscaras del cuadro sin reservas por elemento (T2.3, cuarto paso), frente al tercer paso: `interfaz` 15.681.420 a 15.578.035 instrucciones por cuadro (-0,66 %), `panel` -0,12 %, `texto` -0,15 %, `planos` y `sombras` igual. Reservas de memoria por cuadro: `interfaz` de 348 a 106, `panel` de 356 a 114, `texto` de 247 a 122; `planos` 64 y `sombras` 72 no cambian. Estado, suma de control, glifos y trabajo iguales en las 15 combinaciones de escena y tamaño.

Séptima medida, 1080p, columnas de trabajo de la ruta general reservadas juntas (T2.3, quinto paso), frente al cuarto paso: reservas de memoria por cuadro `planos` de 64 a 22, `sombras` de 72 a 30, `interfaz` de 106 a 55, `panel` de 114 a 63, `texto` de 122 a 56. Instrucciones entre -0,01 % y -0,12 %, dentro de lo que no cambia el tiempo. Estado, suma de control, glifos y trabajo iguales en las 15 combinaciones.

Octava medida, 1080p, fuentes del núcleo en un vector ordenado y lista de dibujo reservada de una vez en la ruta general (T2.3, sexto paso), frente al quinto paso: reservas de memoria por cuadro `planos` de 22 a 17, `sombras` de 30 a 25, `interfaz` de 55 a 45, `panel` de 63 a 53, `texto` de 56 a 45. Instrucciones entre 0 % y -0,21 %. Estado, suma de control, glifos y trabajo iguales en las 15 combinaciones.

Novena medida, desalojo por uso reciente en el host de texto (T1.6, primer paso), frente al sexto paso de T2.3. En las cinco escenas del benchmark no se llega al límite de la caché: instrucciones por cuadro entre -0,00 % y +0,04 %, memoria residente igual o +0,2 MiB, salida igual en las 15 combinaciones. Con muchos tamaños de letra (secuencia de 30 cuadros de 900 x 900 sobre seis páginas de 60 tamaños cada una, 360 tamaños en total, contada con callgrind sobre el proceso entero, que incluye estilo y maquetación): de 32.227 a 30.235 millones de instrucciones (-6,2 %), porque antes la caché se vaciaba entera al pasar de 256 instancias y ahora solo salen las usadas hace más tiempo. Es una secuencia escogida para pasar del límite; con otra que recorra en ciclo más tamaños de los que caben, la ventaja puede ser menor.

Décima medida, escena `escala` y rasterizado de glifos sin cambio de salida, frente al primer paso de T1.6 (`a7747b8`). La escena `escala` mostró que un tamaño nuevo cuesta como un cuadro en frío (44,5 ms de P50 a 1080p frente a 4,5 ms de `texto` repetido) y que el 85 % de ese tiempo es rasterizar glifos. Con 64 tamaños o menos la segunda vuelta ya sale de la caché (1,7 a 2,8 ms); con 128 o más no, ni antes ni después de T1.6, porque una vuelta en ciclo por más tamaños de los que caben expulsa siempre lo que va a necesitar. El cambio está en el núcleo de rasterizado de glifos (`native/src/rendering/text/detail/raster_kernel.h`): cada fila de píxel solo prueba las aristas que la cruzan, y la bisección de 32 pasos de cada cruce con curva salta los pasos cuya respuesta ya se sabe por una horquilla certificada de la raíz, de modo que acaba en el mismo intervalo con muchas menos evaluaciones. Prueba nueva `aether.glyph-raster-exact`: compara con una copia congelada del núcleo anterior estado, medidas y bytes de cada máscara, la reserva de trabajo y lo cobrado a los presupuestos, por las tres entradas; en la CI toma uno de cada 61 glifos de DejaVu Sans y Bold (27.648 máscaras); una pasada con todos los glifos, ocho tamaños y seis fases (1.689.120 máscaras) dio las mismas máscaras. A 1080p, 320 cuadros, mismo equipo: `escala` P50 de 44,5 a 17,6 ms, P95 de 71,9 a 27,9 ms, máximo de 80,6 a 32,3 ms; primer cuadro de `texto` de 40,3 a 20,5 ms y de `interfaz` de 66,2 a 27,6 ms. Sumas de control iguales. Cuadros repetidos sin cambio (instrucciones por cuadro de -0,00 % a +0,02 %). Rasterizar sigue siendo lo que más pesa en `escala`: cada glifo se guarda en 64 fases de subpíxel, así que casi cada aparición de un glifo en un tamaño nuevo es una máscara nueva.

Undécima medida, borrado parcial del cuadro (T2.1, segundo paso), frente a `ddae628`. El núcleo borraba la superficie entera en cada cuadro y en `interfaz` eso era cerca de la mitad del pintado; ahora no borra la caja que un relleno opaco de la superficie raíz va a escribir entera. Instrucciones por cuadro (callgrind, régimen): 1080p `planos` -70,4 %, `sombras` -7,9 %, `interfaz` -53,3 %, `panel` -10,3 %, `texto` -22,7 %; 4K `planos` -73,7 %, `sombras` -8,4 %, `interfaz` -61,4 %, `texto` -34,1 % (`panel` se rechaza en 4K antes y después). Tiempo, mejor P50 de seis pasadas de 120 cuadros: 1080p `planos` 1,63 a 1,18 ms, `sombras` 7,35 a 6,85, `interfaz` 1,77 a 1,08, `panel` 5,80 a 5,51, `texto` 3,46 a 3,28; 4K `planos` 3,63 a 2,45, `sombras` 27,6 a 27,2, `interfaz` 6,36 a 3,96, `texto` 11,0 a 9,0. P99 a 4K: baja en `planos` e `interfaz`, igual dentro del ruido en `sombras` y `texto`. Sumas de control iguales en las nueve combinaciones. La ganancia depende de que la escena tenga un fondo opaco grande; una escena sin fondo no gana nada.

Duodécima medida, pintado de glifos con tablas por color, frente a `e497f34`. El núcleo multiplicaba color y cobertura cuatro veces en cada píxel de cada glifo; ahora lee esos productos de cuatro tablas de 256 entradas que se calculan una vez por color en el cuadro. Instrucciones por cuadro (callgrind, régimen): 1080p `planos` -0,10 %, `sombras` -4,15 %, `interfaz` -10,47 %, `panel` -1,02 %, `texto` -12,03 %; 4K `interfaz` -15,64 %, `texto` -23,45 %. Tiempo, mejor P50 de seis pasadas de 120 cuadros: 1080p `sombras` 6,66 a 6,59 ms, `interfaz` 1,12 a 1,05, `texto` 3,19 a 2,85; 4K `sombras` 26,1 a 25,3, `interfaz` 5,69 a 4,22, `texto` 10,4 a 8,56. P99 baja en las seis combinaciones. Sumas de control iguales. Una escena sin texto (`planos`) no gana nada; la ganancia crece con la superficie cubierta por glifos.

Decimotercera medida, sombras sin recorrer la zona bajo la caja, frente a `0f5742f`. En `sombras` casi todo el trabajo era recorrer los píxeles bajo la caja, donde la cobertura de una sombra exterior es 0 exacto; ahora esas columnas se saltan en las filas donde la igualdad también se da, y el resto se pinta con las tablas por color de los glifos. Instrucciones por cuadro (callgrind, régimen): 1080p `planos` -0,01 %, `sombras` -62,42 %, `interfaz` -2,13 %, `panel` -0,11 %, `texto` -3,59 %; 4K `sombras` -67,07 %, `interfaz` -1,61 %. Tiempo, mejor P50 de seis pasadas de 120 cuadros: 1080p `sombras` 6,84 a 3,92 ms, `interfaz` 1,00 a 0,98, `texto` 2,85 a 2,66; 4K `sombras` 24,4 a 12,7, `interfaz` 4,06 a 3,07, `texto` 6,24 a 6,13. P99 baja en las seis combinaciones. Sumas de control iguales. La ganancia depende de que la caja tape la mayor parte de su sombra; una sombra muy desenfocada sobre una caja pequeña gana poco.

Decimocuarta medida, integrales de borde de las sombras conservadas entre cuadros, frente a `9db782a`. Tras el salto anterior, cerca de un tercio de lo que quedaba en `sombras` eran las 16 `erfc` por columna y por fila de borde, idénticas de un cuadro al siguiente si la sombra no cambia. Ahora se guardan por eje en una caché de la superficie con clave exacta. Instrucciones por cuadro (callgrind, régimen): 1080p `planos` -0,03 %, `sombras` -32,45 %, `interfaz` -0,08 %, `panel` 0,00 %, `texto` -0,08 %; 4K `sombras` -19,76 %, `interfaz` -0,05 %, `texto` -0,10 %. Tiempo, mejor P50 de seis pasadas de 120 cuadros: 1080p `sombras` 3,30 a 2,42 ms; 4K `sombras` 12,06 a 11,24 (P99 13,59 a 11,99), `texto` 7,46 a 7,30. En 4K `interfaz` salió 4,08 a 4,21 ms (P99 4,16 a 4,32) con -0,05 % de instrucciones; lo tomo como ruido de la máquina, pero no lo cuento como mejora. Sumas de control iguales. La ganancia solo aparece cuando las sombras se repiten entre cuadros; una sombra que cambia de tamaño o desenfoque en cada cuadro paga lo mismo que antes más la búsqueda en la caché.

Decimoquinta medida, lista preparada conservada entre cuadros (T2.2), frente a `c850a8f`. Instrucciones por cuadro (callgrind, régimen, 1080p): `planos` -0,48 %, `sombras` -0,08 %, `interfaz` -3,27 %, `panel` -0,30 %, `texto` -7,22 %, `escala` +0,14 %. `escala` cambia de tamaño en cada cuadro y nunca acierta: ese +0,14 % es lo que cuesta escribir y comparar la clave. Tiempo, mejor P50 de seis pasadas de 120 cuadros: 1080p `texto` 3,24 a 2,89 ms, `interfaz` 1,32 a 1,27, `escala` 16,5 a 16,2; 4K `texto` 8,03 a 7,90, `escala` 35,6 a 36,3. En 4K `interfaz` salió 4,62 a 3,33 ms, una diferencia que las instrucciones no explican: la máquina tuvo mucho ruido en esta tanda y no la cuento. Sumas de control iguales. La ganancia solo existe en cuadros cuya lista es igual a la anterior.

Decimosexta medida, plan de dibujo reutilizado cuando la lista preparada y el objetivo son los mismos (T2.2, segundo paso), frente a `c850a8f`. Instrucciones por cuadro (callgrind, régimen, 1080p): `planos` -1,16 %, `sombras` -0,20 %, `interfaz` -10,61 %, `panel` -1,15 %, `texto` -20,94 %, `escala` +0,13 %. Sobre la decimoquinta medida, `texto` baja de 22,10 a 18,83 millones (-14,8 %) e `interfaz` un 7,6 %. En 4K: `interfaz` -4,00 %, `texto` -10,80 %, `sombras` -0,06 %, `escala` +0,08 %. Tiempo, mejor P50 de seis pasadas de 120 cuadros en 1080p: `interfaz` 1,038 a 0,935 ms, `texto` 2,913 a 2,517, `escala` 17,8 a 17,5. Los tiempos en 4K variaron tanto entre pasadas que no los cuento. Sumas de control iguales. `escala` cambia de tamaño cada cuadro y nunca reutiliza nada: su +0,13 % es el coste de la clave.

Decimoséptima medida, cuadro idéntico copiado del confirmado en lugar de repintado (T2.5, daño vacío), frente a `4a84d78`. Instrucciones por cuadro (callgrind, régimen): 1080p `planos` -72,4 %, `sombras` -95,9 %, `interfaz` -77,8 %, `panel` -98,2 %, `texto` -77,0 %, `escala` +0,00 %; 4K `planos` -75,4 %, `sombras` -96,8 %, `interfaz` -80,7 %, `texto` -85,1 %, `escala` +0,00 % (`panel` se rechaza en 4K por el tope de trabajo, en las dos versiones). Tiempo, mejor P50 de cuatro pasadas de 120 cuadros: 1080p `planos` 0,69 a 0,60 ms, `sombras` 2,59 a 0,59, `interfaz` 0,90 a 0,63, `texto` 2,55 a 0,90, `escala` 18,2 a 17,9; 4K `planos` 7,46 a 2,35, `sombras` 19,0 a 2,72, `interfaz` 10,1 a 2,38, `texto` 13,6 a 4,56, `escala` 40,2 a 39,9. Sumas de control iguales. Cinco de las seis escenas del benchmark repiten el mismo cuadro, así que estas cifras son el mejor caso: en una interfaz que cambia algo en cada cuadro, la ganancia es la de `escala`, ninguna, hasta que haya daño parcial. Lo que queda en el cuadro repetido es capturar la lista, escribir su clave y copiar los píxeles.

Decimoctava medida, tope de trabajo que crece con el objetivo (T1.3, segundo paso), frente a `02da1ab`. El tope es de 24 unidades por píxel del objetivo y nunca baja de 50 millones. `panel` en 4K pasa de rechazada a pintada: 84,0 millones de unidades, primer cuadro 88,0 ms, P50 2,84 ms (60 cuadros), suma de control 797.596, igual que con `--reference`. Las otras cinco escenas en 4K y las seis en 1080p dan el mismo estado, el mismo trabajo y la misma suma de control que antes.

Decimonovena medida, repintado parcial por filas entre cuadros (T2.5, segundo paso), frente a `a134749`. Tiempo, P50 de 60 cuadros: 1080p `dano_menu` 1,63 a 0,96 ms, `dano_cabecera` 1,55 a 0,94, `dano_total` 1,59 a 1,56; 4K `dano_menu` 9,80 a 3,87, `dano_cabecera` 10,40 a 4,65, `dano_total` 11,07 a 10,92. Instrucciones por cuadro (callgrind, régimen; incluyen reconstruir la lista fuera del tiempo medido): `dano_menu` -15,8 % en 1080p y -34,4 % en 4K, `dano_total` +0,58 % y +0,36 %. Escenas fijas: `planos` y `sombras` 0 %, `interfaz` y `panel` +0,11 % (4K +0,04 % y +0,05 %), `texto` +0,40 % (4K +0,27 %), `escala` -0,51 % (4K -1,74 %). Sumas de control iguales. La ganancia depende de que el cambio ocupe pocas filas: el daño se mide en bandas de filas de ancho completo, así que un cambio pequeño en la parte de arriba de una columna repinta todo el ancho de esas filas, y un cambio de fondo de toda la página no gana nada.

Vigésima medida, rellenos con radios por esquina y elípticos (T4.2, primer paso), frente a `a38e54e`. Escenas nuevas `radios` y `radios_esquina`: las cajas de `planos` (logo, menú, cabecera y tarjetas) con radio uniforme de 16 px o con `24px 6px 16px 2px / 12px 18px 6px 24px`; el panel quedaba recto porque recorta (ver la medida siguiente). Primer cuadro, mediana de 7 ejecuciones: 1080p 6,7 ms con radio uniforme y 10,3 con radios por esquina; 4K 30,1 y 40,7. Los cuadros siguientes repiten el plan y cuestan lo mismo en las dos. El coste extra está en muestrear 16×16 los píxeles de las cajas de esquina; la cobertura analítica queda pendiente. Escenas de siempre: instrucciones por cuadro sin cambio (±0,01 % en 1080p y 4K) y sumas de control iguales.

Vigesimoprimera medida, recortes con radios por esquina (T4.2, segundo paso), frente a `a38e54e`. `radios` y `radios_esquina` incluyen ahora el panel, que recorta con esos radios. Primer cuadro, mediana de 7 ejecuciones: 1080p 6,8 ms con radio uniforme y 10,2 con radios por esquina; 4K 31,3 y 40,2. Escenas de siempre: sumas de control iguales; instrucciones por cuadro entre -0,01 % y +0,05 % (la mayor en `escala`, que replanifica cada cuadro; 4K +0,03 %).

Vigesimosegunda medida, degradados con radios por esquina (T4.2, tercer paso), frente a `a38e54e`. Escenas nuevas `degradados_radio` y `degradados_esquina`. Primer cuadro, mediana de 7 ejecuciones: 1080p 89,5 ms con radio uniforme y 78,3 con radios por esquina; 4K 290,9 y 201,4; cuadros siguientes 0,77 y 0,78 ms en 1080p (plan reutilizado). La forma por esquina no cuesta más aquí porque sus cajas de esquina suman menos área que las de 16 px, así que tiene menos píxeles de borde (trabajo planificado 32,8 M frente a 49,3 M); la comparación mide estas dos formas, no el coste por píxel. El primer cuadro con degradados es mucho más caro que con color liso (6,8 ms en `radios`): queda anotado como trabajo pendiente. Escenas de siempre: sumas de control iguales en 1080p y 4K; instrucciones por cuadro entre +0,00 % y +0,12 % (`texto` 1080p; 4K como mucho +0,09 %).

Vigesimotercera medida, trazos y bordes de un color con radios por esquina (T4.2, cuarto paso), frente a `a38e54e`. Escenas nuevas `bordes_radio` y `bordes_esquina`. Primer cuadro, mediana de 7 ejecuciones: 1080p 12,0 ms con radio uniforme y 19,9 con radios por esquina (sin bordes, `radios` 6,7 y `radios_esquina` 12,3); 4K 47,4 y 79,7. Cuadros siguientes entre 0,67 y 0,69 ms en 1080p. Escenas de siempre: sumas de control iguales en 1080p y 4K; instrucciones por cuadro entre -0,01 % y +0,08 % (`texto` 1080p).

Vigesimocuarta medida, bordes con color y grosor distintos por lado y radios por esquina (T4.2, quinto paso), frente a `a38e54e`. Escenas nuevas `bordes_lados` (esquinas rectas) y `bordes_lados_esquina` (mismos bordes con radios por esquina y elípticos), solo en logo, menú y tarjetas: con la cabecera y el panel el modelo de coste de los bordes por lado pasa del tope a 1080p también con esquinas rectas. Primer cuadro, mediana de 7 ejecuciones: 1080p 6,4 ms con esquinas rectas y 26,5 con radios (los bordes de un color por esquina, `bordes_esquina`, 19,7); 4K 26,1 y 105,3. Cuadros siguientes 0,66 y 0,68 ms en 1080p. El primer cuadro con radios cuesta unas cuatro veces más porque cada píxel de las cajas de esquina pasa por las 256 muestras con su reparto entre lados. Escenas de siempre: sumas de control iguales en 1080p y 4K; instrucciones por cuadro entre -0,01 % y +0,08 % (`texto` 1080p).

Vigesimoquinta medida, coste de los bordes por lado (T4.2, sexto paso), frente al quinto paso (`b5d565a`), con las dos bibliotecas en la misma máquina y alternadas. Escenas nuevas `bordes_lados_todas` y `bordes_lados_todas_esquina`: los mismos bordes por lado en las cinco clases de caja (logo, menú, cabecera, tarjetas y panel). Antes se rechazaban por el tope de trabajo en 1080p y en 4K; ahora se pintan. Trabajo cobrado (campo `trabajo`): `bordes_lados` de 39.419.856 a 6.784.976 en 1080p y de 157.679.424 a 27.139.904 en 4K; `bordes_lados_esquina` de 45.330.816 a 18.541.952 y de 181.323.264 a 74.167.808. Sumas de control iguales. Primer cuadro, mediana de 7: `bordes_lados_todas` 6,3 ms en 1080p y 31,2 en 4K, `bordes_lados_todas_esquina` 30,3 y 137,2; cuadros siguientes 0,6 y 0,7 ms en 1080p. En el resto de escenas de bordes los tiempos no cambian de forma medible: las diferencias entre las dos bibliotecas van en los dos sentidos y caben en el ruido de esta máquina (unos ±15 %). Escenas de siempre frente a `a38e54e`: sumas de control iguales e instrucciones entre -0,01 % y +0,08 % (`texto` 1080p).

Vigesimosexta medida, sombras exteriores con radios (T4.2, séptimo paso), frente al sexto paso (`4676515`). Escenas nuevas `sombras_radio` y `sombras_esquina`: las sombras de `sombras` sobre las cajas de `radios` (16 px) y de `radios_esquina` (por esquina y elípticos). Antes se rechazaban; ahora se pintan. Trabajo cobrado (campo `trabajo`): 36.294.092 y 47.936.804 en 1080p (tope 50 millones), 115.943.840 y 138.875.650 en 4K (tope 199 millones). Primer cuadro, mediana de 7 ejecuciones: `sombras` 7,0 ms en 1080p y 32,4 en 4K; `sombras_radio` 35,4 y 124,0; `sombras_esquina` 73,5 y 162,3 (en otra tanda de 3, 46 ms en 1080p: esta máquina varía mucho en el primer cuadro). Cuadros siguientes entre 0,68 y 0,73 ms en 1080p, con el plan reutilizado. El primer cuadro con radios cuesta de 5 a 10 veces el de la sombra rectangular, sobre todo por los píxeles que corta un arco de la caja (16×16 subceldas, cada una con su cuadratura) y por los productos por píxel de las muescas; queda anotado como trabajo pendiente. Escenas de siempre: trabajo y sumas de control iguales en 1080p y 4K; instrucciones por cuadro entre -0,004 % y +0,005 %.

Vigesimoséptima medida, recortes redondeados anidados y bordes bajo recorte redondeado (T4.7, primer paso), frente al séptimo paso de T4.2 (`4f8dca9`). Escena nueva `recortes_anidados`: la interfaz con texto, con la ventana recortando con radio de 20 px y, dentro, el panel recortando con 12 px, cajas de 12 px y tarjetas con borde de 1 px. Antes se rechazaba; ahora se pinta. Trabajo cobrado (campo `trabajo`): 21.141.256 en 1080p y 84.528.256 en 4K. Primer cuadro, mediana de 7 ejecuciones: 32,1 ms en 1080p y 86,9 en 4K (en otra tanda, 75 ms en 1080p: el primer cuadro varía mucho en esta máquina). Cuadros siguientes, P50 de 50: 0,63 ms en 1080p y 2,44 en 4K, con el plan reutilizado. No hay en el banco una escena igual sin los recortes con la que compararla, así que no doy un sobrecoste. Escenas de siempre: trabajo y sumas de control iguales en 1080p y 4K; instrucciones por cuadro entre +0,01 % (`texto`) y +0,04 % (`radios`), unas 400 instrucciones más por cuadro.

Vigesimoctava medida, bordes discontinuos con radios (T4.2, octavo paso), frente al primer paso de T4.7 (`dc5068a`). Tres escenas nuevas, sin texto: `bordes_discontinuos` (las tarjetas con borde discontinuo de 2 px y esquinas rectas), `discontinuos_radio` (lo mismo con radio de 16 px) y `discontinuos_esquina` (radios distintos por esquina y elípticos). Primer cuadro, mediana de 7 ejecuciones, y P50 de 30 cuadros: en 1080p, `bordes_discontinuos` 74,4 ms y 0,61 ms (23.127.168 unidades), `discontinuos_esquina` 99,8 ms y 0,65 ms (41.640.192) y `discontinuos_radio` se rechaza con `LIMIT`; en 4K, 303 ms y 7,0 ms (92.508.672), 377 ms y 2,7 ms (192.369.664, tope 199 millones) y 417 ms y 3,8 ms (159.433.728). Sumas de control iguales con `--reference`. El primer cuadro es caro ya sin radios: cada píxel del anillo discontinuo pasa por las 256 muestras del oráculo. Con radios, una muestra de esquina cuesta unos 72 ns (medido aparte con `rounded_dash::dash` frente a 3,3 ns de `border_math::dash`), y en `discontinuos_esquina` hay 241.344 por cuadro. Escenas de siempre: trabajo y sumas de control iguales en 1080p; instrucciones por cuadro frente a `a38e54e` entre −0,01 % (`texto`) y +0,12 % (`planos`).

Vigesimonovena medida, discontinuos rápidos (T4.2, noveno paso), frente a la vigesimoctava. Primer cuadro, mediana de 7 ejecuciones, y P50 de 30 cuadros. En 1080p: `bordes_discontinuos` 8,0 ms y 0,69 ms (7.644.288 unidades, antes 74,4 ms y 23.127.168), `discontinuos_radio` 43,4 ms y 0,69 ms (36.455.680; antes se rechazaba con `LIMIT`) y `discontinuos_esquina` 37,6 ms y 0,69 ms (27.217.152, antes 99,8 ms y 41.640.192). En 4K: 31,8 ms y 2,8 ms (30.577.152, antes 303 ms), 172 ms y 2,8 ms (135.599.104, antes 377 ms) y 143 ms y 2,7 ms (101.741.568, antes 417 ms). Sumas de control iguales a la medida anterior y con `--reference`. El interior de banda de un lado discontinuo ya no se muestrea (16 evaluaciones por píxel en lugar de 256, unos 60 ns medidos aparte); en las escenas con radios el primer cuadro sigue dominado por las muestras de esquina. Escenas de siempre: trabajo y sumas de control iguales; instrucciones por cuadro frente a `a38e54e` iguales a la medida anterior (entre −0,01 % y +0,12 %).
