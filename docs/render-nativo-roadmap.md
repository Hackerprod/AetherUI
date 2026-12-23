# AetherUI: roadmap del motor de render nativo

Fecha: 13 de diciembre de 2026. Base: `main` en `2f920fb` más la rama `render-nativo` (cuatro commits, PR 11 en borrador). Todas las rutas son relativas a `native/` salvo que se diga otra cosa. Los números de línea son de `main` en `2f920fb`; los de archivos que solo existen en la rama (`general/`) son de la rama.

Este documento responde al encargo "Roadmap del motor de renderizado nativo". Se apoya en la auditoría del 13 de diciembre (`AUDITORIA.md`, con citas de archivo y línea) y en el código de la rama. No contiene implementación.

## 0. Cómo leer este documento

- **Medido** quiere decir medido por mí en Linux (contenedor con Xeon a 2,30 GHz, GCC 13.3, Release). **Objetivo** es una meta todavía sin medir. Nada de GPU ni de Windows está medido.
- Cada tarea tiene diez campos: objetivo, problema actual, archivos, diseño, dependencias, riesgos, pruebas, métricas, aceptación y PASS/FAIL.
- **Definición de hecho, común a todas las tareas.** Una tarea no está hecha porque compile o porque una captura se vea bien. Está hecha cuando: (1) sus pruebas están registradas en CTest y pasan en Linux y en Windows, (2) pasan bajo ASan y UBSan, (3) el benchmark de la tarea está en el harness de T0.7 y su resultado está guardado junto al de la línea base, (4) no aumenta la lista de fallos conocidos, y (5) el modo estricto no contiene ninguna aproximación visual.
- **Regla de exactitud.** El backend CPU es la referencia determinista. Todo cambio de CPU que no pretenda cambiar píxeles debe dar salida idéntica byte a byte a la versión anterior. Todo cambio que sí cambie píxeles (por ejemplo, un antialiasing mejor) sube la versión del oráculo y regenera las imágenes de referencia en un commit aparte y revisable.
- **Regla de alcance.** El render propio empieza en la display list pública. Lo que requiera cambiar DOM, CSS, layout, el constructor de la display list o los bindings se marca como **dependencia de motor**, porque en esas partes trabajan otros agentes. Esas tareas no las empiezo sin tu indicación.

## 1. Punto de partida (medido)

| Aspecto | `main` | Rama `render-nativo` |
|---|---|---|
| Panel flex y grid sin texto, por cuadro | 30 ms a 720p, 70 ms a 1080p, 283 ms a 4K | 1,0 ms, 1,3 ms y 4,9 ms |
| Mismo panel con texto (262 comandos) | Se rechaza el cuadro entero | 1,6 ms, 1,8 ms y 10,8 ms tras un primer cuadro de 62 a 89 ms |
| Panel con sombras a 4K | 312 ms | 18 ms |
| Pico de RAM del proceso | 18, 31 y 102 MiB | Igual, más unos 4,5 MiB con texto |
| Hilos, SIMD, teselas | Ninguno | Ninguno |
| Repintado | Completo en cada cuadro | Completo en cada cuadro |
| Reutilización de framebuffer | No | No |
| Caché de glifos entre cuadros | No | Sí, por cara, con vaciado total al llenarse |
| Pruebas (CTest completo) | 387 de 425 | 403 de 426 |

Frente a los presupuestos de cuadro de 16,7 ms (60 FPS) y 8,3 ms (120 FPS): la rama ya cabe en CPU a 720p y 1080p en estas escenas. A 4K con sombras no cabe en 120 FPS, y ninguna escena cabe si además se suma el primer cuadro en frío. Son dos escenas; no bastan para declarar un objetivo cumplido (ver T0.7).

## 2. Arquitectura objetivo

```
HTML/CSS -> DOM -> cascada -> layout -> display list pública        (motor; no se toca)
                                             |
                       [1] Captura y preparación   (una sola: valida, compone matrices y pilas)
                                             |
                       [2] Resolución              (geometría final, recortes, recursos, capas)
                                             |
                             CUADRO RESUELTO       (única representación compartida)
                                             |
                       [3] Composición             (capas, daño, retención, culling)
                               /                         \
                [4a] Backend CPU                     [4b] Backend GPU
                tramos, teselas, SIMD                D3D11 primero, Vulkan después
                               \                         /
                       [5] Superficie y presentación  (memoria, DXGI, X11/Wayland)

        Gestor de recursos persistente (fuentes, glifos, imágenes, degradados): lo usan [2], [4a] y [4b]
```

Contratos:

1. **Display list pública** (`include/aether/aether.h:968-1023`). Es la única entrada. Hoy el render propio necesita además canales laterales privados (`NativePaintList`, `native_srgb_gradients`, `border_groups`); el objetivo es que no haga falta ninguno.
2. **Preparación** (`src/rendering/preparation/`). Ya existe y es neutral. Se queda como está, con una sola captura.
3. **Cuadro resuelto.** No existe. Es la promoción de la estructura privada `DrawData` (`software/render_kernel.h:18`) a formato interno estable: operaciones con geometría final, recorte, referencia a recursos por identidad y árbol de capas. Aquí vive toda la semántica gráfica: qué se admite, cómo se traslada y transforma, qué recorta a qué. No sabe nada de píxeles ni de GPU.
4. **Backends.** Solo ejecutan un cuadro resuelto. Declaran capacidades; lo que un backend no pueda ejecutar con exactitud se rechaza con código de motivo, no se aproxima.
5. **Composición.** Decide qué capas existen, cuáles se repintan y cuáles solo se recomponen.
6. **Superficie y presentación.** Lo específico del sistema operativo queda aquí y en la capa de dispositivo del backend GPU.
7. **Recursos.** Identidades estables (fuente por SHA-256, glifo por fuente, tamaño, índice y fase; imagen por identidad del anfitrión), presupuesto de memoria y desalojo. CPU y GPU comparten identidades y métricas.

Regla sobre la ruta HTML directa (`src/rendering/html_ltr/`, `aether_surface_render_html_ltr`, `aether_b0_source_*`): tiene analizador, admisión CSS y composición de texto propios, es decir, es un segundo camino HTML/CSS. No se amplía. Queda congelada como perfil de pruebas y se retira cuando la ruta general la iguale (T1.8).

## 3. Dictamen sobre los cuatro parches de la rama

| Parche | Dictamen | Correcciones necesarias | Riesgo de arquitectura |
|---|---|---|---|
| 1. Pruebas aceptan ABI menor >= 38 (`28762a6`) | Incorporar | Comparar contra la versión que declara la cabecera en vez de un literal, para que no vuelva a desfasarse (T0.1) | Ninguno |
| 2. Texto en la ruta general (`e915f08`) | Incorporar con correcciones | Quitar las aproximaciones del modo tolerante (T0.4). Marcar como experimental la API nueva (T0.5). Sustituir el vaciado total de la caché por desalojo (T3.1). Unificar la segunda captura (T1.4) | **Alto si se deja como está.** Añade ABI pública (`aether_text_host_*`, `aether_surface_render_with_text`) antes de existir el gestor de recursos, y `general/general_render.cpp` (592 líneas) es una captura paralela a `preparation/aether_command_source.cpp` |
| 3. Rasterizado por tramos (`1d6ef44`) | Incorporar | Registrar en CTest la comparación rápida contra referencia, que hoy es una sonda local (T0.6). Cubrir el único camino que la prueba de mutación no detecta, el salto del hueco de los bordes | Medio. Mete 445 líneas más en `render_impl`, que ya era monolítica. Se resuelve con la partición de T1.2, que debe ir inmediatamente después |
| 4. Oráculo de `b2_inline_wrap` (`778660f`) | Incorporar | Ninguna en el render. La regla de holgura de 1/64 px es del motor; conviene que quien mantiene el layout la confirme | Ninguno |

Aproximaciones del modo tolerante del parche 2 que no pueden quedarse (`AETHER_SURFACE_RENDER_LENIENT`):

| Caso | Qué hace hoy | Destino |
|---|---|---|
| Rotación y sesgo | Pinta sin girar | Rechazo con motivo hasta T4.1 |
| Texto con degradado | Usa el color medio | Pintado exacto desde T4.5 (22 dic) |
| Radios distintos por esquina | Usa el menor | Rellenos de color, recortes, degradados, trazos, bordes por lado sólidos y discontinuos y sombras exteriores pintados (T4.2, pasos 1 a 9); las esquinas de un discontinuo con radios siguen siendo caras en el primer cuadro |
| Sombra de caja con radio | La pinta rectangular | Exterior pintada con su forma desde T4.2 (séptimo paso), con radios uniformes, por esquina o elípticos; sombras rectangulares bajo un recorte redondeado pintadas desde T4.7 (segundo paso) y con radio desde T4.7 (tercer paso); `inset` con rechazo con motivo hasta T4.3 |
| Imagen de fondo, `backdrop-filter`, sombra de texto con desenfoque, barra de scroll | Los omite | Rechazo con motivo hasta T4.6, T4.9, T4.8 y T4.10; la sombra de texto con desenfoque, pintada desde T4.8 (22 dic) |
| Scroll | Pinta en la posición inicial | Rechazo con motivo si el desplazamiento no es 0, hasta T4.10 |

El modo tolerante no es silencioso (devuelve cuántos comandos aproximó u omitió), pero sí produce una imagen distinta de la pedida. Queda solo como herramienta de diagnóstico, nunca como modo de producción.

Fallos de pruebas, separados por origen (CTest completo en la rama, 403 de 426):

- **Del render propio:** `aether.b0-source`. No compila en Release porque sus comprobaciones son `assert` y se compila con `-Werror` (`CMakeLists.txt:2826-2829`). Ya fallaba en `main`. Lo arregla T0.3.
- **Del motor, ya presentes en `main` (22):** `transform-origin-dispatch`, `z-index`, `flex-negative-space`, seis `stylesheet-eof-*`, `stylesheet-source-order-runtime`, `adjacent-cache-runtime`, `transform-parser`, `fixed-viewport`, `measure_computed`, `style-semantic-diff`, `table-cell-final-private`, `contextual-sampler-atomic`, `inline-hanging-oom`, `block-static-position-lifetime`, `inline-units-oom`, `flex-reverse`, `flex-reverse-private`. No los toco: son de DOM, CSS y layout. Solo los medí en Linux; pueden depender de la plataforma.

## 4. Matriz de compatibilidad gráfica

Estado por comando de la display list pública. "Exacto" significa igual a la referencia por píxel. "Rechazo" significa que el cuadro entero no se pinta.

| Comando o capacidad | `main` | Rama, modo estricto | Falta para cobertura completa | Tarea |
|---|---|---|---|---|
| `FILL_ROUNDED_RECT` | Exacto con radio uniforme circular | Igual, y radios por esquina y elípticos desde T4.2 (primer paso) | Bajo un recorte redondeado | T4.2 |
| `STROKE_ROUNDED_RECT` | Exacto con radio uniforme | Igual | Radios por esquina y elípticos | T4.2 |
| `FILL_BORDER_SIDE` | Rechazo si llega suelto | Exacto agrupado: `solid` y `dashed` con o sin radios (T4.2, quinto y octavo paso); `dotted`, `double`, `groove`, `ridge`, `inset` y `outset` en lados rectos (T4.4, primer y segundo paso); los cinco últimos también con radios (tercer paso) y `dotted` con radios (cuarto paso) | Punteado cuyas esquinas se pisan en la línea media o con más de 4096 tramos por lado (rechazo `border_radii` o `dashed_border`); el borde de cada punto del punteado se muestrea (la banda de los otros cinco y el interior y exterior de los puntos, no: T4.4, segundo paso) | T4.4 |
| `DRAW_BOX_SHADOW` | Exterior, sin radio, desenfoque hasta 64 | Igual, y con radios por esquina y elípticos desde T4.2 (séptimo paso) | `inset`, desenfoque mayor (bajo recorte redondeado se pintan la rectangular desde T4.7, segundo paso, y la de radio desde el tercero) | T4.3 |
| `FILL_ROUNDED_RECT_GRADIENT` | Rechazo por la lista pública | Lineal exacto | Mismos límites de radio | T4.2, T4.5 |
| `DRAW_TEXT` | Rechazo | Exacto con glifos propios, de izquierda a derecha, un glifo por carácter | Kerning, itálica, pesos, fallback, bidi, shaping | Fases 3 y 7 |
| `DRAW_TEXT_SHADOW` | Rechazo | Exacto, con y sin desenfoque (T4.8) | Extensión e interior, que CSS no tiene | T4.8 |
| `DRAW_TEXT_GRADIENT` | Rechazo | Degradado recortado por los glifos (T4.5) | Más de 64 paradas | T4.5 |
| `PUSH_CLIP` / `POP_CLIP` | Rectangular y un recorte curvo uniforme; con texto, solo rectangular | Igual, con radios por esquina y elípticos desde T4.2 (segundo paso), curvos anidados y bordes bajo un recorte curvo desde T4.7 (primer paso); texto bajo recorte curvo en la ruta general | Recorte girado (las sombras bajo recorte curvo se pintan desde T4.7: rectangulares en el segundo paso, con radio en el tercero) | T4.7 |
| `PUSH_TRANSFORM` / `POP_TRANSFORM` | Solo traslación | Traslación y escala uniforme | Rotación, sesgo, matriz 2D general | T4.1 |
| `DRAW_BACKGROUND_IMAGE` | Rechazo por la lista pública | Rechazo | Registro de imágenes, posición, tamaño y repetición | T4.6 |
| `APPLY_BACKDROP_FILTER` | Rechazo | Rechazo | `blur`, `brightness`, `contrast`, `saturate` | T4.9 |
| `PUSH/POP_SCROLL_OFFSET` | Rechazo por la lista pública | Solo desplazamiento 0 | Desplazamiento vivo | T4.10, T5.4 |
| `DRAW_SCROLLBAR_CHROME` | Rechazo | Rechazo | Barras | T4.10 |
| `BEGIN/END_PAINT_CHUNK` | Se ignoran | Se ignoran (el daño se calcula por dibujo, T5.2) | Daño y retención por trozo | T5.2 |
| Opacidad de grupo | Hasta 8 niveles, capa de superficie completa | Igual, con caja ajustada al componer | Capas de tamaño ajustado | T2.4 |
| Escala de pantalla | Solo 1, 1,25, 1,5 y 2 | Igual | Cualquier escala | T4.12 |
| Antialiasing | Área exacta en rectas, 16x16 en esquinas | Igual | Cobertura analítica | T2.8 |
| Mezcla | Source-over premultiplicado, sin gamma | Igual | Modos de mezcla | T4.11 |

Lo que hoy depende por completo de Direct2D y DirectWrite o de Cairo y Pango: todo el texto de producción, las transformaciones no triviales, las imágenes, `backdrop-filter`, el scroll, el repintado incremental y la presentación en pantalla.

Lo que el motor todavía no emite (comprobado en la cabecera pública): degradados radiales y cónicos (`aether_background_layer_kind_t` solo tiene lineal e imagen), `font-style` en `DRAW_TEXT` (el comando lleva familia, tamaño, peso, alineación, color y espaciado), decoraciones de texto, modos de mezcla y `filter`. El render propio no puede cubrirlos hasta que la display list los lleve: son **dependencias de motor**.

## 5. Fases y tareas

Orden de fases: 0 consolidación, 1 arquitectura unificada, 2 backend CPU, 3 tipografía base, 4 cobertura gráfica, 5 incremental y composición, 6 backend GPU Direct3D 11, 7 tipografía avanzada, 8 portabilidad. La sección 6 da el camino crítico y lo que puede ir en paralelo.

### Fase 0. Consolidación y base de medida

#### T0.1 Pruebas del render propio ligadas a la versión real de la ABI
- **Objetivo:** que las 14 pruebas `aether.native-surface*` y `aether.native-html-ltr*` no vuelvan a romperse al subir la ABI.
- **Problema actual:** en `main` exigen menor == 38 y la ABI va por 0.50; el parche 1 lo cambia a >= 38, que sigue siendo un literal.
- **Archivos:** `tests/test_native_surface*.c`, `tests/test_native_html_ltr.c`, `tests/test_native_html_static_controls.c`.
- **Diseño:** comparar `aether_abi_version()` contra las macros de versión de `aether.h` y comprobar aparte las capacidades que cada prueba usa.
- **Dependencias:** ninguna.
- **Riesgos:** ninguno técnico.
- **Pruebas:** las 14, más una que falle si la biblioteca y la cabecera difieren.
- **Métricas:** no aplica.
- **Aceptación:** las 14 pasan en `main` + rama, en Linux y Windows, sin literales de versión.
- **PASS / FAIL:** PASS si pasan tras subir artificialmente el menor de la ABI en una compilación de prueba. FAIL si alguna depende de un número fijo.

#### T0.2 Oráculo de `b2_inline_wrap` confirmado
- **Objetivo:** dejar cerrada la regla de ajuste de línea que comprueba la prueba.
- **Problema actual:** la prueba esperaba la regla anterior y abortaba; el parche 4 la alinea con la holgura de 1/64 px del layout.
- **Archivos:** `tests/test_b2_inline_wrap.cpp`.
- **Diseño:** la prueba lee la constante de holgura del propio motor en lugar de repetirla.
- **Dependencias:** confirmación de quien mantiene el layout (dependencia de motor, solo lectura).
- **Riesgos:** que el motor cambie la holgura; por eso se lee y no se copia.
- **Pruebas:** la propia, más casos a un lado y otro del umbral.
- **Métricas:** no aplica.
- **Aceptación:** pasa en ambas plataformas.
- **PASS / FAIL:** PASS si un cambio de la constante en el motor no exige tocar la prueba. FAIL si queda un número copiado.

#### T0.3 `aether.b0-source` compila y se ejecuta en Release
- **Objetivo:** recuperar la única prueba del render propio que hoy ni se construye.
- **Problema actual:** usa `assert` para comprobar; con `NDEBUG` las variables quedan sin uso y `-Werror` detiene la compilación (`CMakeLists.txt:2826-2829`).
- **Archivos:** `tests/test_b0_source.c`, `CMakeLists.txt`.
- **Diseño:** macro de comprobación propia que no depende de `NDEBUG`, como ya hacen otras pruebas con `-UNDEBUG` (`CMakeLists.txt:797-802`).
- **Dependencias:** ninguna.
- **Riesgos:** que al ejecutarse destape fallos reales de la ruta de sesión; se registran como fallos del render, no se silencian.
- **Pruebas:** la propia, en Release y Debug.
- **Métricas:** no aplica.
- **Aceptación:** se construye y pasa, o cada fallo real queda abierto con su causa.
- **PASS / FAIL:** PASS si se ejecuta en Release en ambas plataformas. FAIL si se arregla desactivando comprobaciones.

#### T0.4 Fuera las aproximaciones visuales del modo tolerante
- **Objetivo:** que ningún cuadro salga distinto de lo pedido sin que sea un error explícito.
- **Problema actual:** el parche 2 pinta rotaciones sin girar, texto con degradado en color medio, radios por esquina con el menor, sombras con radio rectangulares, y omite imágenes, filtros y barras (ver sección 3).
- **Archivos:** `src/rendering/general/general_render.cpp`, `general_render.h`, `src/abi/aether_surface.cpp`, `include/aether/aether_text_host.h`, `tests/test_native_surface_general_text.c`.
- **Diseño:** el modo estricto pasa a ser el único de producción. Cada caso no soportado devuelve un código de motivo estable y el índice del comando. El modo tolerante se renombra a diagnóstico, exige un indicador explícito, y su informe enumera cada comando afectado y su motivo.
- **Dependencias:** ninguna.
- **Riesgos:** páginas que hoy "se ven" pasan a rechazarse hasta la fase 4. Es el comportamiento correcto y además mide la cobertura real.
- **Pruebas:** una por motivo de rechazo; prueba de que el modo de producción nunca devuelve OK con comandos aproximados.
- **Métricas:** porcentaje de un corpus de páginas que el modo estricto pinta entero (indicador de cobertura de las fases 3 y 4).
- **Aceptación:** tabla de motivos documentada; ningún camino de producción aproxima.
- **PASS / FAIL:** PASS si cada caso de la sección 3 produce rechazo con su motivo. FAIL si alguno pinta algo distinto de lo pedido.

#### T0.5 API de texto de la rama marcada como experimental
- **Objetivo:** no congelar ABI pública antes de tener el gestor de recursos.
- **Problema actual:** `aether_text_host_*` y `aether_surface_render_with_text` son funciones públicas nuevas; si un binding las adopta, condicionan T1.6 y T1.7.
- **Archivos:** `include/aether/aether_text_host.h`, `src/abi/aether_text_host.cpp`, `src/abi/aether_surface.cpp`.
- **Diseño:** declararlas experimentales tras un bit de capacidad, con estructuras con campo `size`, y documentar que serán sustituidas por el gestor de recursos y las opciones de superficie.
- **Dependencias:** ninguna. Bloquea a T1.6 y T1.7 solo en el nombre final.
- **Riesgos:** bindings de otros agentes que empiecen a usarlas; se avisa en la cabecera.
- **Pruebas:** prueba de capacidad; prueba de tamaños de estructura.
- **Métricas:** no aplica.
- **Aceptación:** ninguna función nueva queda como ABI estable.
- **PASS / FAIL:** PASS si quitar la API experimental no rompe ninguna prueba ajena al render propio. FAIL en caso contrario.

#### T0.6 La exactitud de los tramos, como prueba registrada
- **Objetivo:** que "idéntico byte a byte" lo verifique CTest y no una sonda local.
- **Problema actual:** las 4.200 comparaciones (y 1.700 bajo ASan y UBSan) las hice con una sonda fuera del repositorio; la prueba de mutación no detecta un camino, el salto del hueco de los bordes.
- **Archivos:** `src/rendering/software/render_kernel.h`, `tests/` (prueba nueva), `CMakeLists.txt`.
- **Diseño:** generador determinista de escenas con semilla fija; cada escena se pinta con y sin `AETHER_SURFACE_RENDER_REFERENCE` y se comparan todos los bytes. Casos dirigidos para cada ruta rápida, incluido el hueco de bordes.
- **Dependencias:** ninguna.
- **Riesgos:** duración de la prueba; se limita por tiempo y se deja una versión larga para la noche.
- **Pruebas:** la propia; prueba de mutación documentada (desactivar cada ruta rápida debe cambiar el tiempo y no los bytes; romperla debe hacer fallar la prueba).
- **Métricas:** número de comparaciones y de rutas cubiertas.
- **Aceptación:** 0 bytes distintos; todas las rutas rápidas con al menos un caso que falle si se rompen.
- **PASS / FAIL:** PASS con 0 diferencias y todas las mutaciones detectadas. FAIL con cualquier diferencia o mutación viva.

#### T0.7 Harness de benchmarks reproducible
- **Objetivo:** medir siempre igual, por etapas, y guardar la línea base.
- **Problema actual:** las cifras salen de sondas sueltas con dos o tres escenas y una ejecución; no hay percentiles ni cuenta de asignaciones.
- **Archivos:** `native/bench/` (nuevo), `CMakeLists.txt`.
- **Diseño:** ejecutable que mide por separado preparación, resolución, rasterizado, composición, copia o presentación y cuadro total; primer cuadro en frío y siguientes; P50, P95 y P99 sobre al menos 200 cuadros; RAM (residente y pico), VRAM cuando haya GPU, asignaciones y bytes por cuadro (contador sobre el asignador), transferencias CPU a GPU y draw calls. Escenas: interfaz simple, panel complejo, texto abundante, sombras, imágenes, animación de opacidad y transformación, y scroll; a 720p, 1080p y 4K. Salida en JSON con commit, compilador y máquina. Backends: CPU de `main`, CPU de la rama, GPU propia cuando exista, y Direct2D y Cairo como referencias externas a través de los bindings.
- **Dependencias:** ninguna para CPU. Direct2D necesita una máquina Windows.
- **Riesgos:** ruido en máquinas compartidas; se fija afinidad, se repite y se publica la dispersión.
- **Pruebas:** el harness se ejecuta en CI en modo corto para que no se rompa.
- **Métricas:** las que define.
- **Aceptación:** línea base de `main` y de la rama guardada en el repositorio, reproducible con un comando.
- **PASS / FAIL:** PASS si dos ejecuciones seguidas difieren menos del 5 % en P50. FAIL si una mejora se declara con una sola escena.

#### T0.8 CI del render propio: sanitizadores, Windows y lista de fallos conocidos
- **Objetivo:** que cada commit de la rama se compile y pruebe en Linux y Windows, con ASan y UBSan.
- **Problema actual:** nada de la rama se ha compilado con MSVC. Los 22 fallos del motor tapan regresiones propias.
- **Archivos:** `.github/workflows/ci.yml` (dependencia de motor: lo comparten otros agentes), `CMakeLists.txt`.
- **Diseño:** etiqueta CTest `own-renderer` para las pruebas del render; trabajo de CI que ejecuta esa etiqueta con sanitizadores; archivo de fallos conocidos del motor para distinguir regresiones.
- **Dependencias:** tu visto bueno para tocar el flujo de CI compartido.
- **Riesgos:** diferencias de coma flotante entre GCC y MSVC en un render que presume de bytes exactos; `-ffp-contract=off` ya está para GCC y Clang (`CMakeLists.txt:152`); para MSVC no hay ninguna opción de coma flotante fijada y habrá que fijar `/fp:precise`.
- **Pruebas:** las etiquetadas.
- **Métricas:** tiempo de CI.
- **Aceptación:** verde en ambas plataformas para la etiqueta; mismos bytes en Linux y Windows.
- **PASS / FAIL:** PASS si las imágenes de referencia coinciden byte a byte entre plataformas. FAIL si hay que relajar la comparación de CPU.

#### T0.9 Imágenes de referencia y herramienta de comparación
- **Objetivo:** pruebas visuales de regresión para cada funcionalidad.
- **Problema actual:** las pruebas comparan bytes contra oráculos escritos a mano; no hay corpus visual.
- **Archivos:** `tests/golden/` (nuevo), herramienta de diff en `native/tools/`.
- **Diseño:** imágenes sin compresión con hash; comparador con dos políticas: exacta para CPU, y tolerante con métricas (diferencia máxima por canal, porcentaje de píxeles distintos, error de cobertura en bordes) para GPU.
- **Dependencias:** T0.7 comparte escenas.
- **Riesgos:** tamaño del repositorio; se guardan hashes y solo las imágenes pequeñas.
- **Pruebas:** la herramienta se prueba con imágenes alteradas a propósito.
- **Métricas:** no aplica.
- **Aceptación:** cada fila de la matriz de la sección 4 tiene al menos una imagen de referencia y un caso límite.
- **PASS / FAIL:** PASS si alterar un píxel hace fallar la política exacta. FAIL si una funcionalidad se da por hecha sin imagen de referencia.

### Fase 1. Arquitectura gráfica unificada

#### T1.1 Especificación del cuadro resuelto
- **Objetivo:** definir la única representación que comparten CPU y GPU.
- **Problema actual:** la lista de dibujos resueltos existe solo como `DrawData`, privada de `render_impl` y mezclada con campos de rasterizado.
- **Archivos:** `src/rendering/resolved/` (nuevo), documento en `docs/`.
- **Diseño:** operaciones tipadas (relleno, trazo, grupo de bordes, sombra, degradado, imagen, glifos, inicio y fin de capa), cada una con geometría en píxeles de dispositivo, matriz afín, recorte resuelto (rectángulo más pila de formas), opacidad y referencias a recursos por identidad. Sin punteros a píxeles, sin costes de CPU. Versión y límites propios.
- **Dependencias:** ninguna.
- **Riesgos:** diseñarla a la medida de la CPU; se revisa contra las necesidades de instancing de T6.4 y T6.12 antes de congelarla.
- **Pruebas:** validación estructural; serialización de depuración estable para comparar cuadros resueltos entre versiones.
- **Métricas:** bytes por operación.
- **Aceptación:** documento aprobado; cada comando de la sección 4 tiene su traducción.
- **PASS / FAIL:** PASS si el diseño expresa las 19 etiquetas sin campos específicos de un backend. FAIL si necesita saber quién va a pintar.

#### T1.2 Partir `render_impl` en resolvedor y rasterizador
- **Objetivo:** que validar, trasladar, recortar y admitir se haga una vez, fuera del rasterizador.
- **Problema actual:** `render_impl` (`software/render_kernel.h`, 745 líneas en `main`, más 445 con el parche 3) hace las dos cosas en una función: la pasada 1 resuelve y cobra, la pasada 2 pinta.
- **Archivos:** `src/rendering/software/render_kernel.h`, `software_renderer.cpp`, `src/rendering/resolved/`, `html_ltr/owned_software_renderer.h`.
- **Diseño:** `resolve(PreparedFrame, recursos) -> cuadro resuelto` y `rasterize(cuadro resuelto, destino)`. Se hace en dos pasos: primero extraer sin cambiar comportamiento, después mover las decisiones de admisión a capacidades del backend.
- **Dependencias:** T1.1, T0.6.
- **Riesgos:** regresiones sutiles de bytes; pérdida de rendimiento por la indirección.
- **Pruebas:** T0.6 completa; todas las pruebas `own-renderer`; imágenes de referencia.
- **Métricas:** tiempo de resolución y de rasterizado por separado; no más de un 3 % de pérdida en P50 frente a la rama.
- **Aceptación:** salida idéntica byte a byte a la rama en todo el corpus.
- **PASS / FAIL:** PASS con 0 bytes distintos y pérdida dentro del límite. FAIL con cualquier diferencia de salida.

#### T1.3 Presupuestos por backend
- **Objetivo:** que los límites de trabajo de la CPU no los herede la GPU.
- **Problema actual:** `max_work = 50000000` y los cargos por píxel (`render_kernel.h:14`, `charge` en 131-134) se aplican al resolver.
- **Archivos:** `render_kernel.h`, `src/rendering/resolved/`.
- **Diseño:** el resolvedor calcula un coste neutral (área, número de operaciones, bytes de recursos); cada backend lo convierte en su presupuesto. Se conservan cancelación y límites de memoria.
- **Dependencias:** T1.2.
- **Riesgos:** aflojar protecciones contra entradas hostiles.
- **Pruebas:** pruebas `*-oom` y de límite existentes; casos de coste extremo.
- **Métricas:** no aplica.
- **Aceptación:** mismos rechazos por límite que hoy en CPU.
- **PASS / FAIL:** PASS si las pruebas de límite pasan sin cambios. FAIL si una entrada antes rechazada ahora agota memoria o tiempo.

#### T1.4 Una sola captura de la display list
- **Objetivo:** eliminar la captura duplicada y los canales laterales.
- **Problema actual:** hay dos traductores de la lista pública: `preparation/aether_command_source.cpp` (rechaza texto, degradados y bordes sueltos si no llegan por canales privados) y `general/general_render.cpp` del parche 2.
- **Archivos:** los dos anteriores, `native_paint_list.h`, `display_list_types.h`.
- **Diseño:** un solo traductor desde la lista pública. Texto, degradados y bordes se resuelven con el gestor de recursos y con reglas de la propia lista, sin `text_runs`, `native_srgb_gradients` ni `border_groups` privados.
- **Dependencias:** T1.2. Parcialmente T1.6.
- **Riesgos:** la ruta de sesión HTML depende de esos canales; se mantiene un adaptador hasta T1.8.
- **Pruebas:** todas las `own-renderer`; comparación de cuadros resueltos entre el traductor viejo y el nuevo.
- **Métricas:** tiempo de preparación.
- **Aceptación:** un solo archivo traduce comandos públicos.
- **PASS / FAIL:** PASS si se elimina `general_render.cpp` o `aether_command_source.cpp` sin perder pruebas. FAIL si quedan dos traductores.

#### T1.5 Abstracción de superficie y presentación
- **Objetivo:** que el destino de pintado no sea siempre un vector de bytes copiado.
- **Problema actual:** `FrameStore` (`native_frame.h`) solo entrega memoria; `aether_surface_copy_frame` copia el cuadro dos veces.
- **Archivos:** `native_frame.h/.cpp`, `src/abi/aether_surface.cpp`, `include/aether/aether.h`.
- **Diseño:** interfaz de destino con implementaciones: memoria (la actual), memoria con acceso bloqueado sin copia, y ventana (fase 6). Opciones de creación con campo `size`. Regla de hilo propietario explícita.
- **Dependencias:** T1.2.
- **Riesgos:** vida de los punteros entregados al anfitrión; se entregan con bloqueo y contador de secuencia.
- **Pruebas:** pruebas de `FrameStore` existentes; pruebas de bloqueo y de uso tras redimensionar.
- **Métricas:** tiempo y bytes copiados por cuadro (hoy 2,3, 5,8 y de 20 a 25 ms a 720p, 1080p y 4K).
- **Aceptación:** el anfitrión puede leer el cuadro sin ninguna copia.
- **PASS / FAIL:** PASS si el benchmark muestra 0 bytes copiados en la ruta bloqueada. FAIL si la API nueva rompe las garantías transaccionales del cuadro confirmado.

#### T1.6 Gestor de recursos persistente
- **Objetivo:** fuentes, glifos, imágenes y degradados con identidad estable, presupuesto y desalojo, compartidos por CPU y GPU.
- **Problema actual:** en `main` los glifos mueren con cada sesión; en la rama el `TextHost` vacía toda la caché al llegar a 1024 tamaños (`general/text_host.cpp:150`) y tiene un tope fijo de 48 MiB.
- **Archivos:** `src/rendering/resources/` (nuevo), `general/text_host.*`, `html_ltr/font_provider.h`, `persistent_font_provider.h`.
- **Diseño:** tablas por tipo con claves de contenido (SHA-256 de fuente ya existe en `text/font_source.h`), cuenta de bytes, LRU por generación de cuadro, y notificaciones de alta y baja para que el backend GPU mantenga su atlas.
- **Dependencias:** T1.1.
- **Riesgos:** desalojar algo en uso dentro del cuadro; se fijan los recursos del cuadro en curso.
- **Pruebas:** presión de memoria; desalojo y recarga con salida idéntica; fuga cero bajo ASan.
- **Métricas:** tasa de aciertos, bytes residentes, tiempo del primer cuadro frente a siguientes.
- **Aceptación:** límite configurable respetado siempre; ningún vaciado total.
- **PASS / FAIL:** PASS si con el límite a la mitad la salida es idéntica y la memoria no lo supera. FAIL si el límite se sobrepasa o cambia un píxel.

#### T1.7 Interfaz de backend y selección
- **Objetivo:** elegir CPU o GPU sin tocar la aplicación HTML/CSS.
- **Problema actual:** no hay interfaz; el rasterizador se llama directo desde la ABI. En .NET el backend se elige con `RenderModule` (`bindings/dotnet/src/AetherUI.Core/Rendering/RenderModule.cs`).
- **Archivos:** `src/rendering/backend/` (nuevo), `src/abi/aether_surface.cpp`, `include/aether/aether.h`; bindings (dependencia de motor).
- **Diseño:** `capacidades()`, `comenzar_cuadro()`, `ejecutar(cuadro resuelto)`, `terminar_cuadro()`. Selección en la creación de la superficie: automática, CPU o GPU, con caída a CPU si el dispositivo falla.
- **Dependencias:** T1.2, T1.5.
- **Riesgos:** abstracción demasiado fina que impida el batching; el backend recibe el cuadro entero, no operaciones sueltas.
- **Pruebas:** backend nulo que cuenta operaciones; mismas pruebas sobre cada backend.
- **Métricas:** coste de la indirección.
- **Aceptación:** la misma página se pinta con cualquier backend cambiando una opción.
- **PASS / FAIL:** PASS si el ejemplo .NET cambia de backend sin recompilar la aplicación. FAIL si la aplicación necesita conocer el backend.

#### T1.8 Ruta HTML directa: congelar y retirar
- **Objetivo:** no mantener un segundo camino HTML/CSS.
- **Problema actual:** `html_ltr/admission.cpp` analiza HTML y CSS por su cuenta (8 etiquetas, 30 propiedades) y compone texto propio.
- **Archivos:** `src/rendering/html_ltr/`, `src/abi/aether_b0_source.cpp`, pruebas `b0-*`, `b1-*`, `b2-*`.
- **Diseño:** congelar su admisión. Reescribir sus pruebas sobre la ruta general conforme esta las iguale. Dejar sus entradas de ABI como envoltorios de la ruta general, y retirarlas con aviso.
- **Dependencias:** T1.4, fase 3 para el texto. Decisión tuya sobre la retirada, porque es ABI publicada.
- **Riesgos:** sus pruebas son las más estrictas del render (bytes exactos con texto); no se pierden, se migran.
- **Pruebas:** cada prueba migrada debe pasar en ambas rutas antes de retirar la vieja.
- **Métricas:** líneas de código eliminadas; cobertura conservada.
- **Aceptación:** un solo parser y una sola lógica CSS en el proceso de pintado.
- **PASS / FAIL:** PASS si se borra `admission.cpp` sin perder cobertura. FAIL si se le añade una propiedad nueva.

#### T1.9 Modelo de capas del compositor
- **Objetivo:** representar opacidad, scroll, transformaciones y trozos de pintura como un árbol de capas neutral.
- **Problema actual:** las capas son una pila implícita dentro del rasterizador (`render_kernel.h:556-596`), con buffers del tamaño de la superficie.
- **Archivos:** `src/rendering/compositor/` (nuevo), `src/rendering/resolved/`.
- **Diseño:** el resolvedor emite un árbol de capas con caja, opacidad, transformación y recorte; el compositor decide cuáles se materializan.
- **Dependencias:** T1.1, T1.2.
- **Riesgos:** promover demasiadas capas y gastar memoria; política con presupuesto (T5.3).
- **Pruebas:** grupos anidados hasta el límite; equivalencia con la salida actual.
- **Métricas:** memoria de capas por cuadro.
- **Aceptación:** misma imagen que hoy con capas ajustadas a su caja.
- **PASS / FAIL:** PASS con bytes idénticos. FAIL si una capa ocupa más que su caja.

### Fase 2. Backend CPU

#### T2.1 Reutilizar framebuffers y quitar el borrado doble
- **Objetivo:** cero reservas de framebuffer en cuadros estables.
- **Problema actual:** `FrameStore::prepare` crea un vector nuevo por cuadro (`native_frame.cpp:35-39`) que nace a cero, y el rasterizador lo vuelve a borrar (`render_kernel.h:569-572`).
- **Archivos:** `native_frame.cpp`, `render_kernel.h`.
- **Diseño:** par de buffers persistentes que se intercambian al confirmar; un solo borrado, y solo de la zona que se va a repintar.
- **Dependencias:** ninguna (puede ir antes de la fase 1).
- **Riesgos:** un cuadro fallido no debe ensuciar el confirmado; se conserva la semántica transaccional.
- **Pruebas:** pruebas de `FrameStore`; fallo inyectado a mitad de cuadro.
- **Métricas:** asignaciones y bytes por cuadro; dispersión a 4K (hoy máximos de 20 a 32 ms sobre medianas de 5 a 18 ms).
- **Aceptación:** 0 reservas de framebuffer tras el primer cuadro.
- **PASS / FAIL:** PASS si el contador de asignaciones de framebuffer es 0 y P99 a 4K baja. FAIL si el cuadro confirmado puede verse a medio pintar.

#### T2.2 Quitar copias por cuadro de la lista
- **Objetivo:** no volver a capturar ni preparar una lista que no cambió.
- **Problema actual:** `aether_surface_render` captura, copia cadenas y prepara en cada llamada (`src/abi/aether_surface.cpp:208-226`).
- **Archivos:** `src/abi/aether_surface.cpp`, `preparation/`.
- **Diseño:** identidad y generación de la lista; caché del cuadro preparado y del resuelto por superficie.
- **Dependencias:** T1.2. La generación de la lista puede requerir un campo del constructor (dependencia de motor); alternativa propia: hash del contenido.
- **Riesgos:** usar un cuadro obsoleto; la clave incluye viewport y escala.
- **Pruebas:** mutar un comando debe invalidar; lista idéntica no debe volver a preparar.
- **Métricas:** tiempo de preparación en cuadros repetidos.
- **Aceptación:** preparación 0 en cuadros con lista igual.
- **PASS / FAIL:** PASS si el benchmark muestra 0 preparaciones en la escena estática. FAIL si un cambio de la lista no se refleja.

#### T2.3 Arenas y pools por superficie
- **Objetivo:** cero asignaciones del montón por cuadro en régimen estable.
- **Problema actual:** vectores de dibujos, `std::map` y `std::set` de máscaras (`software_renderer.cpp:5-15`), bloques de sombras y cruces de glifos se reservan cada cuadro.
- **Archivos:** `software_renderer.cpp`, `render_kernel.h`, `text/detail/raster_kernel.h`.
- **Diseño:** arena por cuadro que se reinicia, con capacidad retenida; tablas planas en vez de árboles. Se mantiene la contabilidad de `OwnedBudget`.
- **Dependencias:** T1.2 facilita, no obliga.
- **Riesgos:** retener memoria de un cuadro excepcional; recorte de la arena por histéresis.
- **Pruebas:** pruebas `*-oom`; ASan.
- **Métricas:** asignaciones por cuadro, P99.
- **Aceptación:** 0 asignaciones por cuadro en las escenas del harness tras el calentamiento.
- **PASS / FAIL:** PASS con 0 asignaciones medidas. FAIL si sube la memoria residente más de un 10 %.

#### T2.4 Capas de tamaño ajustado
- **Objetivo:** que una capa de opacidad ocupe su caja y no la superficie.
- **Problema actual:** cada nivel reserva un buffer del tamaño de la superficie (`render_kernel.h:556-560`); a 4K son 31,6 MiB por nivel. La rama ya calcula la caja para componer, pero sigue reservando entera.
- **Archivos:** `render_kernel.h`, `compositor/`.
- **Diseño:** reserva por caja con pool de capas.
- **Dependencias:** T1.9.
- **Riesgos:** cajas mal calculadas con sombras o transformaciones; la caja la da el resolvedor.
- **Pruebas:** `aether.b0-opacity`, `native-surface-opacity`; anidamiento máximo.
- **Métricas:** memoria por capa; tiempo de composición.
- **Aceptación:** memoria de capas proporcional al área cubierta.
- **PASS / FAIL:** PASS con bytes idénticos y memoria menor. FAIL si alguna capa excede su caja.

#### T2.5 Repintado parcial por regiones de daño
- **Objetivo:** pintar solo lo que cambió.
- **Problema actual:** cada cuadro borra y repinta todo; los trozos de pintura se ignoran (`render_kernel.h:539-543`).
- **Archivos:** `compositor/`, `render_kernel.h`, `render_plan.cpp` (solo lectura).
- **Diseño:** el compositor calcula rectángulos de daño comparando cuadros resueltos por trozo; el rasterizador recibe una lista de rectángulos como recorte adicional sobre el framebuffer retenido.
- **Dependencias:** T2.1, T2.2, T1.9. Se completa en T5.2.
- **Riesgos:** daño insuficiente deja restos; modo de verificación que repinta entero y compara.
- **Pruebas:** secuencias de cambios con comparación contra repintado completo, byte a byte.
- **Métricas:** píxeles pintados por cuadro; tiempo con 1 %, 10 % y 100 % de daño.
- **Aceptación:** resultado idéntico al repintado completo en todas las secuencias.
- **PASS / FAIL:** PASS con 0 diferencias y coste proporcional al daño. FAIL con un solo resto visual.

#### T2.6 Teselas y paralelización controlada
- **Objetivo:** usar varios núcleos solo donde compense.
- **Problema actual:** un hilo; la regla de hilo propietario está en `FrameStore`.
- **Archivos:** `render_kernel.h`, `software/` (planificador nuevo).
- **Diseño:** dividir el cuadro en bandas o teselas; cada una recorre la lista resuelta con su recorte. Pool fijo creado por la superficie, sin hilos por cuadro. Resultado independiente del número de hilos porque cada píxel lo escribe una sola tesela.
- **Dependencias:** T1.2, T2.1, T2.3. Decisión por benchmark de T0.7.
- **Riesgos:** sobrecoste en cuadros pequeños (hoy 1 a 2 ms a 1080p); contención; anfitriones que no quieran hilos. Umbral de activación y opción para desactivarlo.
- **Pruebas:** bytes idénticos con 1, 2, 4 y 8 hilos; TSan.
- **Métricas:** escalado por núcleos a 1080p y 4K; P99.
- **Aceptación:** se activa solo por encima del umbral donde gana.
- **PASS / FAIL:** PASS si a 4K reduce P50 al menos un 40 % con 4 núcleos y no empeora 720p. FAIL si la salida depende del número de hilos, o si no alcanza la mejora: entonces no se integra.

#### T2.7 SIMD portable
- **Objetivo:** acelerar los bucles calientes con SSE2, AVX2 y NEON sin cambiar un byte.
- **Problema actual:** todo escalar; mezcla entera de 8 bits canal a canal (`render_kernel.h:143-144`).
- **Archivos:** `software/simd/` (nuevo), `render_kernel.h`.
- **Diseño:** núcleos para relleno opaco, mezcla source-over de tramos, glifos A8, composición de capas y degradados; SSE2 como base en x64, AVX2 por detección en ejecución, NEON en ARM; el escalar queda como referencia. La división exacta entre 255 se hace con la identidad entera habitual para dar los mismos bytes.
- **Dependencias:** T0.6, T1.2. Orden por perfil de T0.7.
- **Riesgos:** diferencias de redondeo; multiplicación de caminos a mantener. Solo se vectoriza lo que el perfil señale.
- **Pruebas:** cada núcleo contra el escalar con entradas exhaustivas donde sea posible (todas las combinaciones de alfa y cobertura).
- **Métricas:** ns por píxel por núcleo y juego de instrucciones.
- **Aceptación:** bytes idénticos en los tres juegos de instrucciones.
- **PASS / FAIL:** PASS si un núcleo gana al menos un 30 % en su escena y es idéntico. FAIL si no llega: ese núcleo no entra.

#### T2.8 Antialiasing analítico
- **Objetivo:** mejor calidad y menos coste en bordes curvos.
- **Problema actual:** esquinas con 256 muestras por píxel (`rounded_area`, `render_kernel.h:30-47`); bordes de degradado con 256 muestras.
- **Archivos:** `render_kernel.h`, `border_math.h`.
- **Diseño:** cobertura analítica de arco de círculo y elipse por píxel; acumulación de cobertura por línea para formas generales (compartida con T2.9).
- **Dependencias:** T0.9 (cambia píxeles: sube la versión del oráculo).
- **Riesgos:** rompe los oráculos de bytes actuales a propósito; se hace en un commit aislado con regeneración revisada.
- **Pruebas:** error máximo de cobertura frente a una referencia de 64x64 muestras; imágenes de referencia nuevas.
- **Métricas:** error de cobertura; tiempo en escenas con radios.
- **Aceptación:** error máximo menor que el del muestreo actual.
- **PASS / FAIL:** PASS si el error máximo baja y el tiempo no sube. FAIL si empeora cualquiera de los dos.

#### T2.9 Rasterizador general de caminos
- **Objetivo:** rellenar y trazar caminos arbitrarios (líneas, cuadráticas, cúbicas, arcos) con transformación afín.
- **Problema actual:** no existe; las únicas curvas son esquinas circulares y contornos de glifos (`text/detail/raster_kernel.h`).
- **Archivos:** `src/rendering/path/` (nuevo), reutilizando el barrido de `raster_kernel.h`.
- **Diseño:** aplanado adaptativo con tolerancia fija, barrido con acumulación de cobertura, regla no cero y par-impar, trazo con uniones y extremos. Es la base de T4.1, T4.2, T4.4 y de las decoraciones de texto.
- **Dependencias:** T1.1.
- **Riesgos:** rendimiento en formas grandes; exactitud numérica. Presupuesto de trabajo como en glifos.
- **Pruebas:** figuras con área conocida; casos degenerados; fuzzing de caminos.
- **Métricas:** ns por píxel cubierto; error de área.
- **Aceptación:** área dentro de 1/255 por píxel frente a la referencia.
- **PASS / FAIL:** PASS si todas las figuras de área conocida cumplen la tolerancia. FAIL con un solo desbordamiento o resultado no determinista.

### Fase 3. Tipografía base

Regla de la fase: CPU y GPU comparten identidad de fuente, de glifo, de métricas y de posición. El layout del motor debe medir con el mismo motor tipográfico que pinta; mientras no lo haga, cada tarea que cambie anchos (kerning, ligaduras) queda detrás de una opción desactivada por defecto. Esa conexión es dependencia de motor.

#### T3.1 Caché persistente de glifos con desalojo
- **Objetivo:** que un glifo se rasterice una vez por proceso y no por sesión, con límite de memoria.
- **Problema actual:** en `main` las máscaras viven en la sesión (`html_ltr/paint_finalize.cpp`, `MaskKey` en 281, `prepare_masks` en 306). En la rama, `general/text_host.cpp:150` vacía todo al llegar a 1024 tamaños y el tope es fijo, 48 MiB.
- **Archivos:** `resources/`, `general/text_host.*`, `html_ltr/paint_finalize.cpp`, `persistent_font_provider.h`.
- **Diseño:** clave (fuente por hash, glifo, tamaño en 26.6, fase subpíxel, variante de trazado); LRU por bytes; fijado por cuadro; misma tabla alimenta el atlas de GPU (T6.5).
- **Dependencias:** T1.6.
- **Riesgos:** fragmentación; se guardan máscaras en páginas.
- **Pruebas:** desalojo forzado con salida idéntica; texto con miles de tamaños (animación de escala).
- **Métricas:** primer cuadro con texto (hoy 62 a 89 ms en la rama) frente a siguientes; tasa de aciertos; bytes.
- **Aceptación:** ningún vaciado total; límite configurable.
- **PASS / FAIL:** PASS si la escena de escala animada mantiene P95 estable y memoria bajo el límite. FAIL si aparece un pico periódico por vaciado.

#### T3.2 Métricas completas de fuente
- **Objetivo:** línea base, ascendente, descendente, interlineado y avances correctos según las tablas de la fuente.
- **Problema actual:** el lector usa lo mínimo de `head`, `hhea`, `hmtx` y `OS/2` (`text/detail/font_kernels.h`); no lee métricas tipográficas de `OS/2`, ni `post` (subrayado), ni tablas verticales.
- **Archivos:** `text/detail/font_kernels.h`, `text/font_source.h`.
- **Diseño:** estructura de métricas por fuente con regla documentada de elección entre `hhea` y `OS/2`; posiciones y grosor de subrayado y tachado.
- **Dependencias:** ninguna.
- **Riesgos:** cambiar la línea base mueve todo el texto; va con T0.9.
- **Pruebas:** fuentes de prueba con métricas conocidas; comparación numérica con los valores de las tablas.
- **Métricas:** no aplica.
- **Aceptación:** métricas iguales a las de la fuente en las DejaVu y en al menos tres familias más.
- **PASS / FAIL:** PASS si cada métrica coincide con la tabla. FAIL si alguna se estima.

#### T3.3 Glifos compuestos con transformación
- **Objetivo:** dibujar bien los glifos compuestos escalados o girados.
- **Problema actual:** el lector solo admite componentes con desplazamiento; los que traen escala o matriz 2x2 se rechazan (`font_kernels.h`, zona 104-150).
- **Archivos:** `text/detail/font_kernels.h`, `text/truetype_outline.h`.
- **Diseño:** aplicar la matriz del componente en coma fija, con las banderas de redondeo y de métricas del estándar; límite de profundidad y de puntos.
- **Dependencias:** ninguna.
- **Riesgos:** recursión maliciosa; ya hay límites, se amplían a la matriz.
- **Pruebas:** fuente sintética con cada tipo de componente; fuzzing (T3.9).
- **Métricas:** no aplica.
- **Aceptación:** todos los glifos de las fuentes del corpus se decodifican.
- **PASS / FAIL:** PASS si el contorno coincide con el calculado a mano en la fuente sintética. FAIL si se rechaza un glifo válido.

#### T3.4 Kerning
- **Objetivo:** aplicar el ajuste entre pares.
- **Problema actual:** no se lee `kern` ni `GPOS` (las DejaVu traen ambas); el avance es el de `hmtx` más `letter_spacing`.
- **Archivos:** `text/detail/font_kernels.h`, composición de texto en `general/` y `html_ltr/paint_finalize.cpp`.
- **Diseño:** tabla `kern` formato 0 primero; el kerning por `GPOS` llega con T7.1 y tiene prioridad cuando exista.
- **Dependencias:** T3.2. Dependencia de motor: el layout mide sin kerning; hasta que mida igual, opción desactivada.
- **Riesgos:** desajuste entre ancho medido y pintado (texto que se sale de su caja).
- **Pruebas:** pares conocidos (AV, To) con avance esperado en unidades de fuente.
- **Métricas:** coste por glifo.
- **Aceptación:** avances iguales a la tabla; ancho pintado igual al medido por el layout cuando se active.
- **PASS / FAIL:** PASS si no hay ninguna línea cuyo ancho pintado supere el medido. FAIL si se activa sin el medidor unificado.

#### T3.5 Decoraciones de texto
- **Objetivo:** subrayado, tachado y línea superior.
- **Problema actual:** `DRAW_TEXT` no lleva decoración (`aether.h`, estructura del comando); el render no las pinta.
- **Archivos:** resolvedor, `resolved/`; cabecera pública (dependencia de motor).
- **Diseño:** rectángulos derivados de las métricas de T3.2, con color y grosor; estilos punteado y ondulado sobre T2.9.
- **Dependencias:** T3.2; que el motor emita la decoración (campo nuevo o comandos de relleno).
- **Riesgos:** ninguno propio.
- **Pruebas:** imágenes de referencia por estilo; salto sobre descendentes cuando se implemente.
- **Métricas:** no aplica.
- **Aceptación:** posición y grosor según la fuente.
- **PASS / FAIL:** PASS si coincide con las métricas de la tabla `post`. FAIL si se usa una posición fija.

#### T3.6 Cursivas y pesos
- **Objetivo:** elegir la cara correcta y sintetizar solo cuando no exista.
- **Problema actual:** `DRAW_TEXT` lleva familia y peso, no estilo; la rama elige por peso entre las caras registradas.
- **Archivos:** `general/text_host.*`, `resources/`.
- **Diseño:** emparejamiento de caras según la regla CSS (peso más cercano, estilo); síntesis declarada: inclinación por transformación de contorno y negrita por engrosado, marcadas como sintéticas en el informe.
- **Dependencias:** T1.6; estilo de fuente en el comando (dependencia de motor).
- **Riesgos:** síntesis de mala calidad tomada por definitiva; se informa siempre.
- **Pruebas:** matriz familia por peso por estilo.
- **Métricas:** no aplica.
- **Aceptación:** misma elección de cara que la regla CSS.
- **PASS / FAIL:** PASS si cada combinación elige la cara esperada. FAIL si se sintetiza habiendo cara real.

#### T3.7 Unicode completo y fuentes de reserva
- **Objetivo:** cualquier punto de código, con caída ordenada a otras fuentes.
- **Problema actual:** el lector ya admite `cmap` en formatos 4 y 12 (`font_kernels.h:245-257`), pero no el 14 (selectores de variación). En `main` un carácter sin glifo es un rechazo; la rama busca en las demás caras registradas de la familia y, si no lo encuentra, pinta el glifo de carácter ausente y lo cuenta (`general/text_host.cpp`), sin cadena de reserva configurable ni segmentación por escritura.
- **Archivos:** `font_kernels.h`, `resources/`, composición de texto.
- **Diseño:** `cmap` formato 14; segmentación del texto en tramos por fuente; cadena de reserva configurable por el anfitrión; glifo de carácter ausente como último recurso, informado.
- **Dependencias:** T1.6. Fuentes del sistema: las aporta el anfitrión como bytes; no se usa la API tipográfica del sistema.
- **Riesgos:** coste de buscar en muchas fuentes; caché de cobertura por fuente.
- **Pruebas:** texto con planos suplementarios; cadena de tres fuentes.
- **Métricas:** tiempo de composición por carácter.
- **Aceptación:** ningún rechazo por carácter ausente.
- **PASS / FAIL:** PASS si el corpus multilingüe se compone entero. FAIL si un carácter con fuente disponible sale como ausente.

#### T3.8 WOFF y WOFF2
- **Objetivo:** decidir y resolver la carga de fuentes web comprimidas.
- **Problema actual:** el lector recibe TrueType sin comprimir. La interfaz objetivo de `Priority_roadmap.md` usa una fuente de iconos en woff2.
- **Archivos:** `text/font_source.h`, `resources/`.
- **Diseño:** WOFF necesita un descompresor DEFLATE y WOFF2 uno Brotli más su transformación de tablas. Opciones: decodificadores propios, o exigir que el motor entregue TrueType ya descomprimido. Recomiendo DEFLATE propio (también sirve para PNG, T4.6) y aplazar Brotli.
- **Dependencias:** decisión tuya, porque afecta al objetivo de cero terceros.
- **Riesgos:** un descompresor propio es superficie de ataque; va con fuzzing.
- **Pruebas:** vectores de prueba del formato; fuzzing.
- **Métricas:** tiempo de carga de fuente.
- **Aceptación:** la fuente de iconos del objetivo se carga por la vía decidida.
- **PASS / FAIL:** PASS si los iconos se pintan sin bibliotecas de terceros. FAIL si entra una dependencia no acordada.

#### T3.9 Fuzzing del lector de fuentes
- **Objetivo:** tratar las fuentes como entrada no confiable de forma demostrable.
- **Problema actual:** hay validación de límites y pruebas dirigidas, pero no fuzzing.
- **Archivos:** `native/fuzz/` (nuevo), `text/`.
- **Diseño:** objetivos libFuzzer para carga de fuente, decodificación de glifo y rasterizado, con ASan y UBSan; corpus inicial con las fuentes de prueba y mutaciones; ejecución corta en CI y larga programada.
- **Dependencias:** T0.8.
- **Riesgos:** ninguno; lo que encuentre se corrige antes de ampliar el lector.
- **Pruebas:** los propios objetivos.
- **Métricas:** cobertura de líneas del lector; ejecuciones sin fallo.
- **Aceptación:** al menos 24 horas acumuladas sin fallo por objetivo antes de cada ampliación de formato.
- **PASS / FAIL:** PASS con 0 fallos y cobertura mayor del 90 % del lector. FAIL con cualquier lectura fuera de límites.

### Fase 4. Cobertura gráfica

Regla de la fase: cada tarea elimina uno o más motivos de rechazo de T0.4. Una tarea termina cuando su comando se pinta exacto en CPU con imagen de referencia y casos límite, no cuando deja de rechazarse.

#### T4.1 Transformaciones afines completas
- **Objetivo:** rotación, sesgo y escala no uniforme en formas, texto e imágenes.
- **Problema actual:** solo traslación exacta en `main` (`translation`, `render_kernel.h:135`; `CLIP_TRANSFORM_CROSSING` en `prepare_kernel.h:98`); la rama añade escala uniforme.
- **Archivos:** resolvedor, `render_kernel.h`, `path/`, texto.
- **Diseño:** la matriz viaja en cada operación resuelta. Traslación y escala uniforme siguen por las rutas rápidas; el resto va por el rasterizador de caminos (formas), contornos transformados antes de rasterizar (texto) y muestreo inverso (imágenes). Recortes transformados como caminos.
- **Dependencias:** T1.1, T2.9.
- **Riesgos:** rendimiento del camino general; calidad del texto girado sin hinting.
- **Pruebas:** rotaciones de 0 a 360 grados en pasos, sesgos, anidamiento; `transform-origin`.
- **Métricas:** coste relativo frente al caso sin girar.
- **Aceptación:** error geométrico menor de 1/16 de píxel en vértices.
- **PASS / FAIL:** PASS si una rotación de 90 grados coincide byte a byte con la figura equivalente dibujada ya girada. FAIL si algo se pinta sin transformar.

#### T4.2 Radios por esquina y elípticos
- **Objetivo:** `border-radius` completo.
- **Problema actual:** el núcleo exige radio único (`area`, `render_kernel.h:138`); la lista pública trae radio horizontal y vertical por esquina.
- **Archivos:** `render_kernel.h`, `border_math.h`, resolvedor.
- **Diseño:** cobertura analítica por esquina elíptica (T2.8); reducción de radios que se solapan según la regla CSS; bordes con radios interiores coherentes.
- **Dependencias:** T2.8.
- **Riesgos:** juntas entre lados de distinto color en esquinas elípticas.
- **Pruebas:** cada esquina distinta, radios mayores que la caja, radios cero mezclados.
- **Métricas:** tiempo frente a radio uniforme.
- **Aceptación:** error de cobertura dentro de la tolerancia de T2.8.
- **PASS / FAIL:** PASS si el caso uniforme da los mismos bytes que antes de la tarea. FAIL si alguna esquina usa un radio que no es el suyo.

#### T4.3 Sombras de caja completas
- **Objetivo:** sombras con radio, extensión, interiores y desenfoque amplio.
- **Problema actual:** solo exteriores, rectangulares, desenfoque de hasta 64 px (`render_kernel.h:384-391`, `603-621`); el desenfoque gaussiano separable se recalcula cada cuadro.
- **Archivos:** `render_kernel.h`, `resources/`.
- **Diseño:** máscara de la forma redondeada desenfocada; para rectángulos redondeados, caché por (tamaño, radios, desenfoque) y dibujo por nueve trozos; sombras interiores recortadas a la caja de relleno.
- **Dependencias:** T4.2, T1.6.
- **Riesgos:** memoria de la caché; coste de desenfoques grandes (aproximación por cajas sucesivas solo si su error se mide y se documenta).
- **Pruebas:** contra una convolución gaussiana de referencia en coma flotante.
- **Métricas:** tiempo de la escena de sombras (hoy 3 a 18 ms en la rama según resolución).
- **Aceptación:** error máximo de 1/255 frente a la referencia.
- **PASS / FAIL:** PASS si la escena de sombras a 4K baja de 8,3 ms con caché caliente. FAIL si el error supera la tolerancia.

#### T4.4 Estilos de borde
- **Objetivo:** todos los estilos que emite el motor en `FILL_BORDER_SIDE`.
- **Problema actual:** solo sólido y discontinuo, sin radio (`BorderGroup`, `render_kernel.h:359-382`).
- **Archivos:** `render_kernel.h`, `border_math.h`, `path/`.
- **Diseño:** punteado, doble, y los estilos con relieve; juntas en diagonal entre lados; bordes curvos con anchos distintos por lado mediante caminos.
- **Dependencias:** T4.2, T2.9.
- **Riesgos:** las reglas de reparto de trazos en esquinas no están del todo fijadas por CSS; se documenta la elegida.
- **Pruebas:** matriz estilo por ancho por radio.
- **Métricas:** tiempo por lado.
- **Aceptación:** ningún rechazo por estilo de borde.
- **PASS / FAIL:** PASS si cada estilo tiene imagen de referencia y caso límite. FAIL si un estilo se pinta como sólido.

#### T4.5 Degradados
- **Objetivo:** degradado lineal completo en formas y en texto.
- **Problema actual:** lineal en formas con restricciones (`render_kernel.h:279-303`); `DRAW_TEXT_GRADIENT` se rechaza en `main` y la rama lo pinta en color medio.
- **Archivos:** `render_kernel.h`, resolvedor, texto.
- **Diseño:** evaluación por píxel con paradas arbitrarias y repetición; el degradado de texto usa la máscara del glifo como cobertura y el degradado como fuente. Radial y cónico quedan diseñados en el cuadro resuelto y se activan cuando el motor los emita (dependencia de motor).
- **Dependencias:** T1.1.
- **Riesgos:** bandas visibles en degradados largos; interpolación con más precisión y tramado opcional documentado.
- **Pruebas:** contra evaluación en coma flotante; ángulos y paradas límite.
- **Métricas:** ns por píxel de degradado.
- **Aceptación:** error máximo de 1/255 por canal.
- **PASS / FAIL:** PASS si el texto con degradado coincide con la referencia. FAIL si queda algún color medio.

#### T4.6 Imágenes de fondo
- **Objetivo:** pintar `DRAW_BACKGROUND_IMAGE` con posición, tamaño, repetición y recorte.
- **Problema actual:** el núcleo sabe pintar imágenes ya decodificadas (`render_kernel.h:511-520`, `696-726`), pero la ruta general no tiene quién se las dé.
- **Archivos:** `resources/`, resolvedor, `render_kernel.h`; ABI de entrega de píxeles.
- **Diseño:** el anfitrión o el motor entregan píxeles ya decodificados por identidad; muestreo bilineal y por área al reducir; repetición por teselas. Decodificadores propios (PNG con el DEFLATE de T3.8; JPEG aparte) como tarea posterior.
- **Dependencias:** T1.6. Quién decodifica es dependencia de motor y decisión tuya.
- **Riesgos:** memoria de imágenes grandes; presupuesto y versiones reducidas.
- **Pruebas:** todas las combinaciones de `background-size`, `position` y `repeat`.
- **Métricas:** tiempo por megapíxel; memoria.
- **Aceptación:** geometría igual a la resuelta por el motor (`has_resolved_geometry`).
- **PASS / FAIL:** PASS si coincide con la referencia en todas las combinaciones. FAIL si una imagen se omite sin error.

#### T4.7 Recortes
- **Objetivo:** recorte rectangular, redondeado y transformado, anidados.
- **Problema actual:** rectangular y redondeado uniforme (`render_kernel.h:522-536`); falla al cruzar transformaciones.
- **Archivos:** resolvedor, `render_kernel.h`, `path/`.
- **Diseño:** pila de recortes resuelta a rectángulo más máscara de cobertura solo cuando hace falta; intersección analítica de rectángulos redondeados alineados.
- **Dependencias:** T4.1, T4.2.
- **Riesgos:** máscaras del tamaño de la superficie; se limitan a la caja.
- **Pruebas:** anidamiento, recorte dentro de capa de opacidad, recorte girado.
- **Métricas:** coste del recorte curvo.
- **Aceptación:** sin fugas de píxeles fuera del recorte.
- **PASS / FAIL:** PASS si ningún píxel fuera del recorte cambia en la batería. FAIL con uno solo.

#### T4.8 Sombra de texto con desenfoque
- **Objetivo:** `DRAW_TEXT_SHADOW` completo.
- **Problema actual:** exacto solo sin desenfoque en la rama; con desenfoque se omite en modo tolerante.
- **Archivos:** texto, `render_kernel.h`.
- **Diseño:** máscara del tramo de texto, desenfoque separable sobre A8, composición con el color de la sombra; caché por tramo.
- **Dependencias:** T3.1.
- **Riesgos:** coste en texto largo; caché y límite de radio.
- **Pruebas:** contra referencia gaussiana.
- **Métricas:** tiempo por tramo.
- **Aceptación:** error máximo de 1/255.
- **PASS / FAIL:** PASS con la referencia. FAIL si se omite.

#### T4.9 `backdrop-filter`
- **Objetivo:** desenfoque, brillo, contraste y saturación del fondo.
- **Problema actual:** `APPLY_BACKDROP_FILTER` se rechaza.
- **Archivos:** compositor, `render_kernel.h`.
- **Diseño:** leer la región ya pintada bajo el elemento, aplicar la cadena de filtros y recortar a la forma redondeada. Obliga a un orden de pintado con lectura del destino, que el compositor debe modelar.
- **Dependencias:** T1.9, T4.2.
- **Riesgos:** es lo más caro de la lista; interfiere con el repintado parcial (el daño debe ampliarse al radio del filtro).
- **Pruebas:** contra referencia; con daño parcial.
- **Métricas:** tiempo por megapíxel filtrado.
- **Aceptación:** error dentro de tolerancia y daño correcto.
- **PASS / FAIL:** PASS si el repintado parcial y el completo coinciden. FAIL si hay restos al mover el contenido de debajo.

#### T4.10 Scroll y barras de desplazamiento
- **Objetivo:** contenido desplazado de verdad y barras pintadas.
- **Problema actual:** `PUSH_SCROLL_OFFSET` se acepta solo con desplazamiento cero o se pinta en la posición inicial; `DRAW_SCROLLBAR_CHROME` se rechaza.
- **Archivos:** resolvedor, compositor; ABI para desplazamientos vivos (dependencia de motor).
- **Diseño:** el desplazamiento por contenedor (`scroll_container_id`) es una entrada del cuadro, no un dato fijo de la lista; las barras son formas normales.
- **Dependencias:** T1.9. Se completa en T5.4.
- **Riesgos:** dos fuentes de verdad del desplazamiento (motor y compositor).
- **Pruebas:** contenedores anidados; límites de desplazamiento.
- **Métricas:** ver T5.4.
- **Aceptación:** misma imagen que repintando con el contenido ya desplazado.
- **PASS / FAIL:** PASS con bytes idénticos a esa referencia. FAIL si algo se pinta en la posición inicial.

#### T4.11 Modos de mezcla y filtros
- **Objetivo:** dejar preparado `mix-blend-mode` y `filter`.
- **Problema actual:** el motor no los emite; el render solo hace source-over premultiplicado (`render_kernel.h:731-734`).
- **Archivos:** `resolved/`, compositor.
- **Diseño:** campo de modo de mezcla en la capa del cuadro resuelto; implementación de CPU de los modos separables; se activa cuando exista el comando.
- **Dependencias:** T1.9; comandos nuevos (dependencia de motor).
- **Riesgos:** trabajo sin uso; solo se reserva el diseño hasta que el motor lo emita.
- **Pruebas:** fórmulas contra la especificación de composición.
- **Métricas:** no aplica todavía.
- **Aceptación:** el cuadro resuelto admite el campo sin cambios de formato.
- **PASS / FAIL:** PASS si añadir un modo no cambia la versión del cuadro resuelto. FAIL si exige rediseñarlo.

#### T4.12 Escala de pantalla arbitraria
- **Objetivo:** cualquier factor de escala.
- **Problema actual:** solo 1, 1,25, 1,5 y 2 (`render_kernel.h:192`).
- **Archivos:** resolvedor, `render_kernel.h`.
- **Diseño:** escala racional en coma fija; ajuste a píxel de bordes finos según regla documentada.
- **Dependencias:** T1.2.
- **Riesgos:** líneas de 1 px que se emborronan; regla de ajuste.
- **Pruebas:** barrido de 1 a 3 en pasos de 0,05.
- **Métricas:** no aplica.
- **Aceptación:** ningún rechazo por escala.
- **PASS / FAIL:** PASS si los cuatro factores actuales dan los mismos bytes que antes. FAIL si alguno cambia sin subir la versión del oráculo.

#### T4.13 Revisión de límites
- **Objetivo:** límites que protejan sin impedir páginas reales.
- **Problema actual:** topes fijos (profundidad de opacidad 8, `render_kernel.h:274`; límites de `paint_snapshot.hpp:14-15`; HTML de 64 KiB y viewport de 2048 px como máximo en la sesión HTML, `src/abi/aether_surface.cpp:101-103`).
- **Archivos:** `paint_snapshot.hpp`, `render_kernel.h`, `aether_surface.cpp`.
- **Diseño:** límites configurables por superficie con valores por defecto medidos sobre el corpus; cada rechazo por límite informa de cuál.
- **Dependencias:** T1.3.
- **Riesgos:** subir un límite sin presupuesto de memoria asociado.
- **Pruebas:** corpus real más casos hostiles.
- **Métricas:** porcentaje del corpus rechazado por límite.
- **Aceptación:** 0 rechazos por límite en el corpus; casos hostiles siguen rechazados.
- **PASS / FAIL:** PASS si ambas condiciones se cumplen. FAIL si un caso hostil agota memoria.

### Fase 5. Render incremental y composición

Principio: un cambio de layout obliga a nueva lista; un cambio de pintura, a repintar su trozo; un cambio de composición (scroll, transformación, opacidad), solo a recomponer capas ya pintadas. Una interfaz estática no hace nada.

#### T5.1 Retención: cuadro sin cambios, trabajo cero
- **Objetivo:** que pedir un cuadro idéntico no cueste CPU ni memoria.
- **Problema actual:** cada llamada repinta todo (1 a 18 ms en la rama, 30 a 310 ms en `main`).
- **Archivos:** `src/abi/aether_surface.cpp`, compositor.
- **Diseño:** identidad del cuadro resuelto anterior; si coincide, se devuelve el cuadro confirmado y un informe de "sin cambios".
- **Dependencias:** T2.2.
- **Riesgos:** falso "sin cambios"; la identidad incluye recursos y desplazamientos.
- **Pruebas:** mil cuadros idénticos; cambio mínimo detectado.
- **Métricas:** tiempo y asignaciones en cuadro sin cambios; uso de CPU en reposo.
- **Aceptación:** menos de 50 microsegundos y 0 asignaciones por cuadro sin cambios.
- **PASS / FAIL:** PASS si el proceso en reposo no consume CPU medible por render. FAIL si repinta algo.

#### T5.2 Daño por trozos de pintura
- **Objetivo:** convertir los cambios de la lista en regiones de daño mínimas.
- **Problema actual:** `BEGIN_PAINT_CHUNK` y `END_PAINT_CHUNK` llevan `style_node_id` pero se ignoran (`render_kernel.h:539-543`, `prepare_kernel.h:108-110`); existe `render_plan.cpp` con salidas de pintura reutilizables que el render propio no consume. El backend Direct2D del binding .NET tiene su propio plan de daño, que compara listas comando a comando (`Direct2DRenderBackend.DamagePlan.cs`).
- **Archivos:** compositor, `resolved/`, `render_plan.cpp` (lectura).
- **Diseño:** hash por trozo; trozos iguales en la misma posición no generan daño; unión de rectángulos de daño con límite de número; conexión con el plan incremental del motor si ya lo calcula (dependencia de motor, solo consumo).
- **Dependencias:** T2.5, T1.9.
- **Riesgos:** desbordes de un trozo fuera de su caja (sombras); la caja de daño la da el resolvedor.
- **Pruebas:** secuencias aleatorias de mutaciones contra repintado completo.
- **Métricas:** área dañada frente a área cambiada real.
- **Aceptación:** bytes idénticos al repintado completo.
- **PASS / FAIL:** PASS con 0 diferencias en 10.000 secuencias. FAIL con una.

#### T5.3 Capas persistentes
- **Objetivo:** conservar entre cuadros las capas caras que no cambian.
- **Problema actual:** no hay capas entre cuadros.
- **Archivos:** compositor, `resources/`.
- **Diseño:** promoción a capa persistente por política (contenedor con scroll, elemento animado, subárbol caro y estable) con presupuesto de memoria y degradación ordenada cuando se agota.
- **Dependencias:** T1.9, T2.4, T1.6.
- **Riesgos:** explosión de memoria; coste de componer muchas capas.
- **Pruebas:** presión de memoria; equivalencia con y sin capas.
- **Métricas:** RAM de capas; tiempo de composición.
- **Aceptación:** misma imagen con y sin promoción.
- **PASS / FAIL:** PASS si la memoria de capas nunca supera el presupuesto. FAIL si la política cambia un píxel.

#### T5.4 Scroll por composición
- **Objetivo:** desplazar sin repintar el contenido.
- **Problema actual:** cada desplazamiento exige lista nueva y repintado total.
- **Archivos:** compositor; ABI de desplazamiento (dependencia de motor).
- **Diseño:** el contenido del contenedor vive en una capa mayor que su ventana visible; desplazar es componer con otro origen y pintar solo la franja nueva.
- **Dependencias:** T4.10, T5.3.
- **Riesgos:** elementos fijos y pegajosos dentro del contenedor; `backdrop-filter` sobre contenido que se desplaza.
- **Pruebas:** scroll continuo contra repintado completo.
- **Métricas:** P95 y P99 del cuadro durante scroll a 1080p y 4K.
- **Aceptación:** píxeles pintados por cuadro proporcionales a la franja nueva.
- **PASS / FAIL:** PASS si el scroll a 4K en CPU cumple 16,7 ms en P95 en la máquina de referencia. FAIL si repinta el contenedor entero.

#### T5.5 Animaciones de transformación y opacidad
- **Objetivo:** animar sin repintar el contenido de la capa.
- **Problema actual:** cualquier cambio repinta todo.
- **Archivos:** compositor.
- **Diseño:** transformación y opacidad son propiedades de la capa; el motor comunica el valor del cuadro sin rehacer la lista.
- **Dependencias:** T5.3, T4.1. Canal de valores animados (dependencia de motor).
- **Riesgos:** calidad al escalar una capa ya rasterizada; se vuelve a rasterizar al terminar o al pasar un umbral.
- **Pruebas:** animación contra repintado completo con tolerancia documentada durante el movimiento y exactitud al parar.
- **Métricas:** P95 del cuadro en animación.
- **Aceptación:** 0 repintados de contenido durante la animación.
- **PASS / FAIL:** PASS si el contador de rasterizado no sube durante la animación y el cuadro final es exacto. FAIL en caso contrario.

#### T5.6 Descarte de lo invisible
- **Objetivo:** no resolver ni pintar lo que no se ve.
- **Problema actual:** el recorte se aplica al pintar, no antes; lo tapado por un relleno opaco se pinta igual.
- **Archivos:** resolvedor, compositor.
- **Diseño:** descarte por viewport y por recorte al resolver; oclusión conservadora por rectángulos opacos grandes.
- **Dependencias:** T1.2.
- **Riesgos:** oclusión mal calculada con radios o transparencia; solo rectángulos opacos sin radio al principio.
- **Pruebas:** equivalencia byte a byte con el descarte desactivado.
- **Métricas:** operaciones descartadas; tiempo en páginas largas.
- **Aceptación:** bytes idénticos.
- **PASS / FAIL:** PASS si una página 10 veces más alta que el viewport cuesta lo mismo que una de un viewport. FAIL con cualquier diferencia de imagen.

#### T5.7 Planificador de cuadros y reposo
- **Objetivo:** pintar solo cuando hay daño y entregar a tiempo.
- **Problema actual:** el ritmo lo decide cada binding. El PR 10 de tu repositorio añade ritmo de cuadros DXGI opcional en .NET.
- **Archivos:** ABI de superficie; bindings (dependencia de motor).
- **Diseño:** la superficie expone "hay trabajo pendiente" y una estimación de coste; el anfitrión decide cuándo. Sin temporizadores propios en el núcleo.
- **Dependencias:** T5.1, T1.5. Coordinación con el PR 10.
- **Riesgos:** duplicar lógica con el binding.
- **Pruebas:** escena estática durante 60 s sin ningún repintado.
- **Métricas:** uso de CPU en reposo; latencia de entrada a pantalla.
- **Aceptación:** 0 cuadros pintados sin daño.
- **PASS / FAIL:** PASS si la escena estática no pinta. FAIL si hay trabajo periódico.

### Fase 6. Backend GPU propio: Direct3D 11

Regla de la fase: solo Direct3D 11 y DXGI como API del sistema. Nada de Direct2D ni DirectWrite. Geometría, shaders HLSL, atlas y composición son código de AetherUI. El backend consume el mismo cuadro resuelto que la CPU y nunca sube un framebuffer de CPU completo por cuadro. Los shaders se compilan a bytecode en la compilación del proyecto con el compilador del SDK de Windows, que es herramienta de construcción y no dependencia en ejecución. Nada de esto se ha podido probar todavía: mi entorno es Linux, así que la fase exige una máquina o un CI con Windows.

#### T6.1 Capa de dispositivo mínima
- **Objetivo:** interfaz interna de GPU que D3D11 implemente hoy y Vulkan mañana.
- **Problema actual:** no existe.
- **Archivos:** `src/rendering/gpu/rhi/` (nuevo), `src/rendering/gpu/d3d11/`.
- **Diseño:** buffers, texturas, shaders, estados, destinos y una lista de órdenes de dibujo. Pensada para lo que este render necesita, no una abstracción general.
- **Dependencias:** T1.1, T1.7.
- **Riesgos:** abstraer de más o de menos; se valida escribiendo el esqueleto de Vulkan (T8.1) antes de congelarla.
- **Pruebas:** dispositivo WARP en CI; capa de depuración de D3D11 sin avisos.
- **Métricas:** no aplica.
- **Aceptación:** ningún tipo de D3D11 fuera de `gpu/d3d11/`.
- **PASS / FAIL:** PASS si el resto del árbol compila sin cabeceras de Windows. FAIL si un tipo de D3D se filtra al cuadro resuelto.

#### T6.2 Presentación DXGI
- **Objetivo:** presentar directo en la ventana.
- **Problema actual:** el binding .NET presenta por Direct2D sobre su propia cadena de intercambio.
- **Archivos:** `gpu/d3d11/`, T1.5; `bindings/dotnet` (dependencia de motor).
- **Diseño:** cadena de intercambio en modo flip, redimensionado, presentación con rectángulos de daño, sincronización vertical configurable; convive con el ritmo de cuadros del PR 10.
- **Dependencias:** T6.1, T1.5.
- **Riesgos:** propiedad de la ventana compartida con el binding; integración con WPF o WinForms si se usan.
- **Pruebas:** redimensionado continuo; minimizar y restaurar; varios monitores con distinta escala.
- **Métricas:** latencia de presentación.
- **Aceptación:** presentación sin copia intermedia.
- **PASS / FAIL:** PASS si no hay lectura de vuelta ni subida de cuadro completo. FAIL si aparece cualquiera de las dos.

#### T6.3 Pipeline de shaders
- **Objetivo:** juego reducido de shaders HLSL propios, precompilados.
- **Problema actual:** no existen.
- **Archivos:** `gpu/shaders/` (nuevo), `CMakeLists.txt`.
- **Diseño:** pocos pipelines (forma con distancia con signo, glifo, imagen, composición, desenfoque); constantes por cuadro y datos por instancia; alfa premultiplicado en todo el camino, igual que la CPU.
- **Dependencias:** T6.1.
- **Riesgos:** diferencias de espacio de color con la CPU; se fija sRGB sin linealizar, como hace hoy la CPU, y se documenta.
- **Pruebas:** compilación en CI; cada shader con una escena mínima frente a la CPU.
- **Métricas:** número de pipelines y de cambios de estado por cuadro.
- **Aceptación:** bytecode incluido en la biblioteca; sin compilación en ejecución.
- **PASS / FAIL:** PASS si la biblioteca arranca sin el compilador de shaders instalado. FAIL si depende de él en ejecución.

#### T6.4 Rectángulos redondeados y bordes
- **Objetivo:** la primitiva más frecuente, por instancias.
- **Problema actual:** no existe en GPU.
- **Archivos:** `gpu/`, shaders.
- **Diseño:** un quad por forma; el pixel shader evalúa la distancia con signo del rectángulo con radios elípticos por esquina y deriva la cobertura; bordes como diferencia de dos formas; lados de distinto color con selección por diagonal.
- **Dependencias:** T6.3, T4.2 (misma definición geométrica).
- **Riesgos:** la cobertura por distancia difiere de la analítica de CPU en esquinas muy pequeñas; tolerancia en T6.15.
- **Pruebas:** matriz de T4.2 y T4.4 frente a CPU.
- **Métricas:** formas por milisegundo; draw calls.
- **Aceptación:** dentro de la tolerancia de T6.15.
- **PASS / FAIL:** PASS si la matriz completa cumple la tolerancia. FAIL si algún estilo cae a subir píxeles de CPU.

#### T6.5 Atlas de glifos A8
- **Objetivo:** texto en GPU con las mismas máscaras que la CPU.
- **Problema actual:** no existe.
- **Archivos:** `gpu/`, `resources/`.
- **Diseño:** el gestor de recursos (T3.1) notifica altas y bajas; el backend mantiene páginas de atlas A8 con empaquetado por estantes, subida solo de rectángulos nuevos y desalojo por páginas; un quad por glifo, por instancias.
- **Dependencias:** T3.1, T6.3.
- **Riesgos:** agotar el atlas con muchos tamaños; páginas múltiples y desalojo coordinado con el cuadro en curso.
- **Pruebas:** mismas escenas de texto que CPU; presión del atlas.
- **Métricas:** bytes subidos por cuadro (0 en régimen estable); VRAM del atlas.
- **Aceptación:** texto idéntico a CPU cuando el glifo cae en píxel entero y sin transformación (muestreo punto a punto).
- **PASS / FAIL:** PASS si en ese caso la diferencia con CPU es 0. FAIL si se sube el atlas entero por cuadro.

#### T6.6 Degradados
- **Objetivo:** degradados evaluados en el shader.
- **Problema actual:** no existe.
- **Archivos:** shaders, `gpu/`.
- **Diseño:** paradas en una textura de rampa por degradado en caché, o evaluadas en el shader si son pocas; misma parametrización que T4.5.
- **Dependencias:** T6.3, T4.5.
- **Riesgos:** precisión de 8 bits en la rampa; rampa de mayor precisión.
- **Pruebas:** frente a CPU.
- **Métricas:** no aplica.
- **Aceptación:** dentro de tolerancia.
- **PASS / FAIL:** PASS con la tolerancia. FAIL si se rasteriza en CPU y se sube.

#### T6.7 Sombras
- **Objetivo:** sombras de caja y de texto en GPU.
- **Problema actual:** no existe.
- **Archivos:** shaders, `gpu/`.
- **Diseño:** para rectángulos redondeados, evaluación cerrada o por textura en caché con nueve trozos, igual que T4.3; para formas generales y texto, desenfoque separable en dos pasadas sobre destino intermedio.
- **Dependencias:** T6.4, T4.3.
- **Riesgos:** la forma cerrada es una aproximación del gaussiano; su error se mide contra la referencia de CPU.
- **Pruebas:** frente a CPU.
- **Métricas:** tiempo de la escena de sombras.
- **Aceptación:** dentro de tolerancia.
- **PASS / FAIL:** PASS con la tolerancia. FAIL si el error visible supera lo documentado.

#### T6.8 Imágenes y texturas
- **Objetivo:** imágenes de fondo en GPU.
- **Problema actual:** no existe.
- **Archivos:** `gpu/`, `resources/`.
- **Diseño:** texturas persistentes por identidad de recurso, con niveles reducidos; atlas para imágenes pequeñas; repetición por coordenadas.
- **Dependencias:** T4.6, T6.3.
- **Riesgos:** VRAM; presupuesto y desalojo.
- **Pruebas:** matriz de T4.6 frente a CPU.
- **Métricas:** VRAM; subidas por cuadro.
- **Aceptación:** 0 subidas en régimen estable.
- **PASS / FAIL:** PASS con la tolerancia y 0 subidas. FAIL si una imagen se vuelve a subir sin cambiar.

#### T6.9 Recortes
- **Objetivo:** recorte rectangular, redondeado y por camino.
- **Problema actual:** no existe.
- **Archivos:** `gpu/`, shaders.
- **Diseño:** rectángulo alineado por tijera; redondeado por distancia en el shader de la forma recortada; anidados o girados por stencil.
- **Dependencias:** T6.4, T4.7.
- **Riesgos:** la tijera rompe lotes; se ordena para agrupar.
- **Pruebas:** batería de T4.7.
- **Métricas:** lotes rotos por recorte.
- **Aceptación:** sin fugas.
- **PASS / FAIL:** PASS si ningún píxel fuera del recorte cambia. FAIL con uno.

#### T6.10 Transformaciones
- **Objetivo:** matriz afín por instancia.
- **Problema actual:** no existe.
- **Archivos:** shaders.
- **Diseño:** la matriz viaja por instancia; la cobertura por distancia se corrige con las derivadas de pantalla.
- **Dependencias:** T6.4, T4.1.
- **Riesgos:** texto girado desde atlas A8 pierde calidad; se rasterizan máscaras para la transformación cuando supera un umbral.
- **Pruebas:** batería de T4.1.
- **Métricas:** no aplica.
- **Aceptación:** dentro de tolerancia.
- **PASS / FAIL:** PASS con la tolerancia. FAIL si la GPU gira distinto que la CPU más allá de ella.

#### T6.11 Capas, mezcla y `backdrop-filter`
- **Objetivo:** composición de capas en GPU.
- **Problema actual:** no existe.
- **Archivos:** `gpu/`, compositor.
- **Diseño:** destinos intermedios en pool por tamaño; composición con opacidad; lectura del fondo para `backdrop-filter` mediante copia de la región; modos de mezcla por estado de mezcla o por shader.
- **Dependencias:** T1.9, T5.3, T4.9.
- **Riesgos:** cambios de destino caros; se minimizan con el orden del compositor.
- **Pruebas:** baterías de opacidad y de filtro.
- **Métricas:** cambios de destino por cuadro; VRAM de capas.
- **Aceptación:** dentro de tolerancia.
- **PASS / FAIL:** PASS con la tolerancia y VRAM bajo presupuesto. FAIL si no.

#### T6.12 Lotes, instancias y sincronización
- **Objetivo:** pocas llamadas de dibujo y cero esperas.
- **Problema actual:** no existe.
- **Archivos:** `gpu/`.
- **Diseño:** agrupar por pipeline y textura respetando el orden de pintado; buffers de instancias dinámicos con mapeo sin espera; nunca leer de la GPU en el camino del cuadro.
- **Dependencias:** T6.4, T6.5.
- **Riesgos:** reordenar rompe el orden de pintado; solo se agrupa lo contiguo o lo que no se solapa.
- **Pruebas:** equivalencia con el modo de una llamada por operación.
- **Métricas:** draw calls por cuadro; tiempo de CPU del backend; bytes transferidos.
- **Aceptación:** el panel de referencia en menos de 20 llamadas.
- **PASS / FAIL:** PASS si agrupar no cambia la imagen y reduce llamadas al menos 10 veces. FAIL si cambia un píxel fuera de tolerancia.

#### T6.13 Caminos y curvas
- **Objetivo:** formas generales en GPU.
- **Problema actual:** no existe.
- **Archivos:** `gpu/`, `path/`.
- **Diseño:** primera versión: máscara de cobertura rasterizada en CPU (T2.9), en caché en atlas. Después, evaluar cobertura en GPU por stencil o por acumulación, solo si las medidas lo justifican.
- **Dependencias:** T2.9, T6.5.
- **Riesgos:** caminos animados obligan a subir máscaras cada cuadro; ahí compensa la versión en GPU.
- **Pruebas:** batería de T2.9.
- **Métricas:** bytes subidos por cuadro en escenas con caminos.
- **Aceptación:** dentro de tolerancia.
- **PASS / FAIL:** PASS con la tolerancia. FAIL si un camino estático se sube más de una vez.

#### T6.14 Pérdida de dispositivo
- **Objetivo:** recuperarse sin cerrar la aplicación.
- **Problema actual:** no existe.
- **Archivos:** `gpu/d3d11/`, `resources/`.
- **Diseño:** todos los recursos de GPU se reconstruyen desde el gestor de recursos, que es la fuente de verdad en CPU; si la recreación falla, caída al backend de CPU.
- **Dependencias:** T1.6, T1.7.
- **Riesgos:** estados a medias.
- **Pruebas:** pérdida inyectada en cada punto del cuadro.
- **Métricas:** tiempo de recuperación.
- **Aceptación:** el cuadro siguiente a la pérdida es correcto.
- **PASS / FAIL:** PASS en 1.000 pérdidas inyectadas sin fallo ni fuga. FAIL con una sola caída.

#### T6.15 Tolerancias y pruebas frente a la CPU
- **Objetivo:** definir cuándo la GPU "coincide" con la CPU.
- **Problema actual:** no hay criterio.
- **Archivos:** `tests/`, herramienta de T0.9.
- **Diseño:** propuesta inicial, a ajustar con medidas: interior de formas opacas, diferencia 0; bordes con antialiasing, hasta 2/255 por canal; texto en píxel entero, 0; degradados, hasta 1/255; desenfoques, hasta 2/255; como mucho un 0,5 % de píxeles fuera del interior exacto, y ninguno con diferencia mayor de 8/255. Pruebas separadas para cobertura, color, composición, recorte y geometría. En CI se usa WARP, que es determinista; en GPU reales se aplica la tolerancia y no se exige igualdad de bytes.
- **Dependencias:** T0.9.
- **Riesgos:** una tolerancia amplia tapa errores; por eso las pruebas dirigidas por categoría.
- **Pruebas:** las propias; imágenes con errores inyectados que deben detectarse.
- **Métricas:** histograma de diferencias por escena.
- **Aceptación:** tolerancias documentadas con su justificación medida.
- **PASS / FAIL:** PASS si cada error inyectado (recorte de un píxel, canal intercambiado, falta de premultiplicado) se detecta. FAIL si alguno pasa.

#### T6.16 Integración con .NET
- **Objetivo:** elegir el backend propio desde la aplicación sin tocar el HTML ni el CSS.
- **Problema actual:** `WindowsDirect2DRenderModule` es la única vía en Windows.
- **Archivos:** `bindings/dotnet/` (dependencia de motor: módulo nuevo junto al de Direct2D, sin modificar el existente).
- **Diseño:** módulo de render nativo que implementa `IRenderBackend` delegando en la superficie nativa; selección por configuración; Direct2D sigue como opción y como referencia.
- **Dependencias:** T1.7, T6.2. Tu visto bueno para añadir el módulo al binding.
- **Riesgos:** solaparse con el trabajo de otros agentes en el binding.
- **Pruebas:** ejemplo .NET con los tres backends.
- **Métricas:** las de T0.7 en los tres.
- **Aceptación:** cambiar de backend es una línea de configuración.
- **PASS / FAIL:** PASS si la misma aplicación corre con CPU propia, GPU propia y Direct2D. FAIL si hay que cambiar la aplicación.

#### T6.17 Daño y retención en GPU
- **Objetivo:** aplicar la fase 5 al backend de GPU.
- **Problema actual:** no existe.
- **Archivos:** `gpu/`, compositor.
- **Diseño:** capas persistentes como texturas; scroll y animaciones recomponen sin volver a dibujar; presentación con rectángulos de daño.
- **Dependencias:** T5.3, T5.4, T5.5, T6.11.
- **Riesgos:** VRAM.
- **Pruebas:** baterías de la fase 5 sobre GPU.
- **Métricas:** tiempo de GPU y de CPU por cuadro en scroll y animación; consumo en reposo.
- **Aceptación:** en reposo, 0 llamadas de dibujo.
- **PASS / FAIL:** PASS si scroll y animación a 4K cumplen 8,3 ms en P95 en la GPU de referencia. FAIL si en reposo se sigue presentando.

### Fase 7. Tipografía avanzada

Cada tarea de esta fase amplía un lector de datos no confiables: no empieza sin T3.9 en marcha y no termina sin su objetivo de fuzzing.

#### T7.1 GSUB y GPOS: ligaduras, kerning por clases y marcas
- **Objetivo:** composición OpenType para escrituras simples.
- **Problema actual:** `GSUB` y `GPOS` se ignoran; la correspondencia es un carácter, un glifo.
- **Archivos:** `text/shaping/` (nuevo), `text/shaped_run.h`.
- **Diseño:** lector de listas de escrituras, características y búsquedas; tipos de búsqueda por orden de uso real: sustitución simple, ligaduras, pares, marca sobre base, contextuales. Motor de composición propio, sin HarfBuzz.
- **Dependencias:** T3.4, T3.7, T3.9. Dependencia de motor: el layout debe medir con este compositor.
- **Riesgos:** es la tarea tipográfica más grande; la especificación tiene muchos casos. Se entrega por tipos de búsqueda, cada uno con pruebas.
- **Pruebas:** corpus de cadenas con secuencia de glifos y posiciones esperadas, generado una vez con una herramienta externa usada solo como oráculo de pruebas, nunca enlazada.
- **Métricas:** glifos compuestos por milisegundo; caché de tramos compuestos.
- **Aceptación:** latín, griego y cirílico con ligaduras y kerning de `GPOS` iguales al oráculo.
- **PASS / FAIL:** PASS con el 100 % del corpus de esas escrituras. FAIL si una característica se aplica a medias sin informar.

#### T7.2 Bidireccionalidad
- **Objetivo:** texto de derecha a izquierda y mixto.
- **Problema actual:** la ruta HTML directa se llama `html_ltr` porque solo admite izquierda a derecha.
- **Archivos:** `text/bidi/` (nuevo).
- **Diseño:** algoritmo bidireccional de Unicode con sus tablas generadas desde los datos oficiales; reordenación por línea tras el ajuste.
- **Dependencias:** T7.1. Dependencia de motor: el ajuste de línea vive en el layout.
- **Riesgos:** repartir responsabilidades con el layout.
- **Pruebas:** la batería de conformidad oficial del algoritmo.
- **Métricas:** coste por carácter.
- **Aceptación:** conformidad completa.
- **PASS / FAIL:** PASS con el 100 % de la batería oficial. FAIL con menos.

#### T7.3 Escrituras complejas
- **Objetivo:** árabe, hebreo con marcas, devanagari y similares.
- **Problema actual:** no soportadas.
- **Archivos:** `text/shaping/`.
- **Diseño:** formas contextuales árabes primero (unión de letras), después modelos silábicos índicos; segmentación por escritura.
- **Dependencias:** T7.1, T7.2.
- **Riesgos:** alcance muy grande; se prioriza por las lenguas que necesites.
- **Pruebas:** corpus con oráculo externo, como T7.1.
- **Métricas:** no aplica.
- **Aceptación:** por escritura, 100 % de su corpus.
- **PASS / FAIL:** PASS por escritura con su corpus completo. FAIL si se declara soporte con corpus parcial.

#### T7.4 Hinting
- **Objetivo:** mejorar la nitidez del texto pequeño en pantallas de baja densidad.
- **Problema actual:** `fpgm`, `prep` y las instrucciones de glifo se ignoran; el rasterizado es sin hinting (`q1_unhinted`, `text/truetype_raster.h:5`).
- **Archivos:** `text/`.
- **Diseño:** dos caminos a evaluar con medidas y capturas: ajuste automático ligero solo vertical (alinear alturas a la rejilla), o intérprete completo de instrucciones TrueType. Recomiendo empezar por el primero: mucho menos código y superficie de ataque.
- **Dependencias:** T3.2, T3.9.
- **Riesgos:** un intérprete de instrucciones es una máquina virtual con entrada no confiable.
- **Pruebas:** comparación visual a 9 a 14 px con y sin; fuzzing del intérprete si se hace.
- **Métricas:** contraste de trazos horizontales; coste por glifo.
- **Aceptación:** mejora medible de nitidez sin cambiar avances.
- **PASS / FAIL:** PASS si mejora la métrica de contraste y no cambia ningún ancho de línea. FAIL si altera el layout.

#### T7.5 OpenType CFF y CFF2
- **Objetivo:** fuentes con contornos cúbicos.
- **Problema actual:** se rechazan (`font_kernels.h:30`).
- **Archivos:** `text/cff/` (nuevo), `text/truetype_outline.h` (segmento cúbico).
- **Diseño:** intérprete de charstrings tipo 2 con subrutinas y límites de pila y profundidad; contornos cúbicos al rasterizador de T2.9.
- **Dependencias:** T2.9, T3.9.
- **Riesgos:** otro intérprete con entrada no confiable.
- **Pruebas:** fuentes CFF de prueba; fuzzing.
- **Métricas:** tiempo de decodificación por glifo.
- **Aceptación:** las fuentes del corpus se decodifican enteras.
- **PASS / FAIL:** PASS con el corpus y 24 h de fuzzing sin fallo. FAIL con cualquier lectura fuera de límites.

#### T7.6 Fuentes variables
- **Objetivo:** ejes de peso, anchura e inclinación.
- **Problema actual:** `fvar` y `gvar` se rechazan.
- **Archivos:** `text/variations/` (nuevo).
- **Diseño:** `fvar`, `avar`, `gvar` y variación de métricas; la instancia (coordenadas normalizadas) entra en la clave de glifo.
- **Dependencias:** T3.1, T3.6, T3.9.
- **Riesgos:** explosión de la caché con animación de ejes.
- **Pruebas:** instancias con nombre frente a sus equivalentes estáticas.
- **Métricas:** coste de instanciar un glifo.
- **Aceptación:** instancia con nombre igual a la fuente estática correspondiente dentro de una unidad de fuente.
- **PASS / FAIL:** PASS con esa igualdad. FAIL si se interpola mal un contorno.

#### T7.7 Fuentes de color y emoji
- **Objetivo:** glifos en color.
- **Problema actual:** COLR v0 y CPAL hechos (ver la sección 9); falta COLR v1.
- **Archivos:** `text/color/` (nuevo), `resolved/` (glifo como imagen o como capas).
- **Diseño:** primero capas de color planas (COLR versión 0 con CPAL), que reutilizan el rasterizador; después degradados de COLR versión 1; los formatos de mapa de bits exigen decodificador PNG (T4.6).
- **Dependencias:** T3.7, T4.5.
- **Riesgos:** el atlas A8 no basta; hace falta un segundo atlas de color en GPU.
- **Pruebas:** fuente de color de prueba.
- **Métricas:** VRAM del atlas de color.
- **Aceptación:** emoji de capas planas correctos en CPU y GPU.
- **PASS / FAIL:** PASS con la fuente de prueba en ambos backends. FAIL si sale en un solo color sin informar.

#### T7.8 Investigación: texto vectorial en GPU
- **Objetivo:** decidir si compensa rasterizar contornos directamente en GPU.
- **Problema actual:** el plan base usa máscaras A8 en atlas.
- **Archivos:** documento y prototipo fuera del camino de producción.
- **Diseño:** prototipo de cobertura por curva en el shader frente al atlas, en texto animado, girado y muy grande.
- **Dependencias:** T6.5, T6.10.
- **Riesgos:** dedicar tiempo sin retorno; tarea acotada con criterio de salida.
- **Pruebas:** las de tolerancia.
- **Métricas:** tiempo de GPU, VRAM y calidad frente al atlas.
- **Aceptación:** informe con recomendación.
- **PASS / FAIL:** PASS si el informe decide con medidas en al menos tres escenas. FAIL si se integra sin ellas.

#### T7.9 Investigación: gamma y subpíxel
- **Objetivo:** decidir sobre mezcla con corrección de gamma y antialiasing de subpíxel.
- **Problema actual:** cobertura lineal sobre sRGB sin corregir, escala de grises.
- **Archivos:** documento y prototipo.
- **Diseño:** medir legibilidad y coste; el subpíxel complica composición y transformaciones, así que la opción por defecto es no hacerlo.
- **Dependencias:** T3.1.
- **Riesgos:** cambiar la mezcla cambia todas las imágenes de referencia.
- **Pruebas:** comparativas visuales con Direct2D y Cairo como referencia externa.
- **Métricas:** contraste percibido; coste.
- **Aceptación:** decisión documentada.
- **PASS / FAIL:** PASS si la decisión se toma con capturas y medidas. FAIL si se cambia la mezcla sin regenerar y revisar referencias.

### Fase 8. Portabilidad y sustitución de los backends externos

#### T8.1 Backend Vulkan
- **Objetivo:** GPU propia en Linux y base para móvil.
- **Problema actual:** no existe.
- **Archivos:** `src/rendering/gpu/vulkan/` (nuevo).
- **Diseño:** segunda implementación de la capa de T6.1; shaders desde la misma fuente, compilados a SPIR-V en la construcción.
- **Dependencias:** fase 6 estable.
- **Riesgos:** si exige cambiar el cuadro resuelto o el compositor, T6.1 estaba mal; por eso su esqueleto se escribe durante T6.1.
- **Pruebas:** las de T6.15 con un rasterizador de software de Vulkan en CI.
- **Métricas:** las de T0.7.
- **Aceptación:** misma batería que D3D11.
- **PASS / FAIL:** PASS si no se toca parser, layout, cuadro resuelto ni compositor. FAIL si hay que tocarlos.

#### T8.2 ARM y móvil
- **Objetivo:** CPU con NEON y GPU en ARM.
- **Problema actual:** no se ha compilado para ARM.
- **Archivos:** `software/simd/`, CMake, CI.
- **Diseño:** compilación cruzada y pruebas bajo emulación; presupuestos de memoria más bajos por defecto.
- **Dependencias:** T2.7, T8.1.
- **Riesgos:** orden de bytes y alineación en el lector de fuentes; ya lee byte a byte, se verifica.
- **Pruebas:** toda la etiqueta `own-renderer` en ARM64.
- **Métricas:** las de T0.7 en un dispositivo de referencia.
- **Aceptación:** mismos bytes de CPU que en x64.
- **PASS / FAIL:** PASS con imágenes de referencia idénticas. FAIL si difieren.

#### T8.3 ABI estable y resto de bindings
- **Objetivo:** que todos los bindings puedan usar el render nativo con una ABI versionada.
- **Problema actual:** la ABI de superficie nativa solo la ejercen pruebas en C.
- **Archivos:** `include/aether/aether.h`, bindings (dependencia de motor).
- **Diseño:** política de versiones y capacidades; estructuras con `size`; guía de integración; las funciones experimentales de T0.5 se sustituyen por las definitivas.
- **Dependencias:** T1.5, T1.7.
- **Riesgos:** congelar pronto.
- **Pruebas:** prueba de compatibilidad binaria entre versiones menores.
- **Métricas:** no aplica.
- **Aceptación:** un binding además de .NET integra el render nativo.
- **PASS / FAIL:** PASS si un binario compilado contra la versión anterior sigue funcionando. FAIL si no.

#### T8.4 Retirada progresiva de Direct2D y Cairo
- **Objetivo:** que el render propio sea el predeterminado y los externos queden como referencia opcional.
- **Problema actual:** hoy son los únicos completos.
- **Archivos:** bindings (dependencia de motor), documentación.
- **Diseño:** criterios de cambio por plataforma: cobertura del corpus al 100 % en modo estricto, benchmarks de T0.7 iguales o mejores en P95 en todas las escenas, cero regresiones visuales revisadas, y un periodo con el propio como opción antes de ser el predeterminado.
- **Dependencias:** fases 4, 5 y 6; fase 7 según las lenguas que necesites.
- **Riesgos:** cambiar antes de tiempo.
- **Pruebas:** corpus completo en ambos.
- **Métricas:** todas las de T0.7 frente a Direct2D y Cairo.
- **Aceptación:** decisión tuya con los datos delante.
- **PASS / FAIL:** PASS si se cumplen todos los criterios en la plataforma. FAIL si falla uno: el externo sigue siendo el predeterminado ahí.

### Tareas transversales de exactitud y seguridad

#### TX.1 Fuzzing de la display list y del cuadro resuelto
- **Objetivo:** que ninguna lista de comandos, por malformada que sea, cause lectura o escritura fuera de límites, bucle sin fin o consumo sin tope.
- **Problema actual:** hay validación y pruebas dirigidas de límites y de memoria agotada; no hay fuzzing.
- **Archivos:** `native/fuzz/`, `preparation/`, resolvedor.
- **Diseño:** fuzzing estructurado que genera listas con pilas desbalanceadas, números no finitos, tamaños extremos y cadenas inválidas.
- **Dependencias:** T0.8.
- **Riesgos:** ninguno.
- **Pruebas:** los objetivos.
- **Métricas:** cobertura; horas sin fallo.
- **Aceptación:** 24 h acumuladas sin fallo antes de cada publicación.
- **PASS / FAIL:** PASS con 0 fallos. FAIL con uno.

#### TX.2 Pruebas de estrés y de larga duración
- **Objetivo:** detectar fugas y degradación.
- **Problema actual:** no hay pruebas largas.
- **Archivos:** `native/bench/`, CI programado.
- **Diseño:** horas de cuadros con mutaciones, redimensionados, cambio de fuentes y, en GPU, pérdidas de dispositivo; se vigila memoria y percentiles.
- **Dependencias:** T0.7.
- **Riesgos:** ninguno.
- **Pruebas:** la propia.
- **Métricas:** pendiente de memoria residente y de P99 a lo largo del tiempo.
- **Aceptación:** memoria y P99 planos.
- **PASS / FAIL:** PASS si la memoria no crece tras el calentamiento en 4 horas. FAIL si crece.

#### TX.3 Cancelación y presupuestos conservados
- **Objetivo:** que cada fase mantenga cancelación, presupuestos de memoria y semántica transaccional del cuadro.
- **Problema actual:** existen (`OwnedBudget`, `charge`, `FrameStore`); el riesgo es perderlos al reorganizar.
- **Archivos:** todos los de las fases 1, 2 y 6.
- **Diseño:** lista de invariantes comprobada por pruebas: un cuadro fallido no altera el confirmado; todo bucle largo consulta la cancelación; toda reserva pasa por presupuesto.
- **Dependencias:** acompaña a cada tarea.
- **Riesgos:** ninguno.
- **Pruebas:** fallo de reserva inyectado en cada punto; cancelación en cada fase.
- **Métricas:** latencia de cancelación.
- **Aceptación:** invariantes verdes en cada PR.
- **PASS / FAIL:** PASS si la inyección exhaustiva no deja estado a medias. FAIL si lo deja una vez.

## 6. Camino crítico y trabajo en paralelo

**Camino crítico** (cada paso bloquea al siguiente):

1. T0.4, T0.6 y T0.1: la rama queda sin aproximaciones, con su exactitud y sus pruebas registradas.
2. T0.7 y T0.9: sin medida y sin imágenes de referencia nada posterior puede darse por terminado.
3. T1.1 y T1.2: cuadro resuelto y partición de `render_impl`. Es el cuello de botella de todo el plan: CPU avanzada, compositor y GPU dependen de ello.
4. T1.6, T1.7 y T1.9: recursos, interfaz de backend y modelo de capas.
5. T3.1 y T2.9: caché de glifos y rasterizador de caminos, que desbloquean la cobertura.
6. Fase 4 (T4.1, T4.2 y T4.5 primero): cobertura completa en CPU, que es la referencia.
7. T6.1 a T6.5 y T6.15: primera imagen por GPU con formas y texto, comparada con la CPU.
8. T5.2 a T5.5 y T6.17: incremental y composición en ambos backends.
9. T8.4: sustitución de los backends externos.

**Pueden ir en paralelo sin comprometer la arquitectura:**

- Dentro de la fase 0, todas las tareas son independientes entre sí.
- T2.1 (framebuffers) y T2.3 (arenas) no dependen del cuadro resuelto y pueden hacerse durante la fase 1.
- T3.2, T3.3, T3.4 y T3.9 (lector de fuentes) solo tocan `text/` y avanzan en paralelo con las fases 1 y 2.
- T2.9 (caminos) es un módulo nuevo; solo necesita la especificación T1.1.
- En la fase 4, una vez hechas T1.2 y T2.9, cada tarea toca un comando distinto y son paralelas, salvo las cadenas T4.2, T4.3 y T4.4, y T4.1 con T4.7.
- En la fase 6, tras T6.3, las primitivas T6.4 a T6.10 son paralelas.
- La fase 7 es paralela a las fases 5 y 6 porque vive en `text/`.

**No deben ir en paralelo:** dos tareas que cambien a la vez `render_kernel.h` antes de T1.2; cualquier tarea de GPU antes de congelar T1.1; SIMD (T2.7) o hilos (T2.6) antes de tener T0.6 y T0.7.

**Con otros agentes del motor:** las tareas marcadas con dependencia de motor necesitan tu decisión o un cambio de su lado. Ninguna de este plan modifica parser, CSS, layout ni el constructor de la display list.

## 7. Benchmarks y objetivos

Lo medido hasta hoy está en la sección 1. Lo siguiente son objetivos, no resultados.

- **Presupuestos:** 16,7 ms por cuadro para 60 FPS y 8,3 ms para 120 FPS, de principio a fin (preparación, resolución, rasterizado, composición y presentación). El objetivo de rasterizado es la mitad del presupuesto, para dejar margen al motor y a la presentación.
- **CPU, objetivo:** 60 FPS de cuadro completo a 1080p en todas las escenas del harness y a 4K con repintado parcial; 120 FPS a 1080p en escenas de interfaz con daño parcial. A 4K con repintado total de escenas pesadas no lo prometo en CPU: la sombra a 4K está hoy en 18 ms.
- **GPU, objetivo:** 120 FPS a 4K en todas las escenas, con 0 bytes de cuadro subidos por CPU y consumo nulo en reposo.
- **Memoria, objetivo:** RAM estable tras el calentamiento, con cada caché bajo su límite configurado; VRAM bajo presupuesto con desalojo.
- **Regla de comparación:** una mejora se declara solo con todas las escenas y resoluciones, P50, P95 y P99, y la máquina descrita. Si una escena empeora más de un 5 %, se dice y se justifica o no se integra.
- **Referencias externas:** Direct2D y Cairo se miden con las mismas escenas a través de los bindings. Son la vara para T8.4, no una dependencia.

## 8. Riesgos globales y decisiones que necesito de ti

**Riesgos**

- El motor tipográfico completo (fase 7) es por sí solo un proyecto del tamaño del resto del render. Por eso va al final y por escrituras.
- Todo lo de Direct3D 11 está sin probar: no tengo Windows. Sin CI o máquina con Windows, la fase 6 no puede cumplir la definición de terminado.
- El texto se mide en el layout y se pinta en el render. Mientras sean dos implementaciones, kerning y ligaduras pueden descuadrar líneas.
- La exactitud byte a byte entre GCC y MSVC no está comprobada.
- La partición de `render_impl` (T1.2) toca el archivo más delicado; se hace sin cambiar un byte de salida o no se hace.

**Decisiones abiertas**

1. Formatos comprimidos (WOFF2, PNG, JPEG): ¿decodificadores propios, o el motor entrega datos ya descomprimidos? (T3.8, T4.6)
2. Estilo de fuente y decoraciones en `DRAW_TEXT`, degradados radial y cónico, modos de mezcla, desplazamientos vivos: necesitan campos o comandos nuevos en la display list, que es zona de tus otros agentes. (T3.5, T3.6, T4.5, T4.10, T4.11)
3. Medidor de texto único para layout y render. (T3.4, T7.1)
4. Retirar la ruta HTML directa, que es ABI publicada. (T1.8)
5. Tocar el flujo de CI compartido y añadir un módulo al binding .NET. (T0.8, T6.16)
6. Lenguas prioritarias para la fase 7. (T7.2, T7.3)

## 9. Registro de avance

Este apartado se actualiza con cada entrega en la rama `render-nativo`. "Implementada" significa código y pruebas en la rama, probados en Linux (GCC 13.3, Release y ASan+UBSan). Ninguna tarea está "completada" según la sección 0 mientras no pase también en Windows con MSVC, y la rama todavía no ejecuta CI.

| Tarea | Estado | Qué hay en la rama | Qué falta para cerrarla |
|---|---|---|---|
| T0.1 | Implementada | Las 14 pruebas del render propio comparan la versión con `AETHER_ABI_VERSION_CURRENT`, sin número literal | Comprobar con una subida artificial del minor; Windows |
| T0.3 | Implementada | `aether_b0_source_test` compila y pasa en Release (`-UNDEBUG`) | Windows |
| T0.4 | Implementada | El modo estricto rechaza con motivo estable (`aether_surface_render_reason_t`) y lista de incidencias por comando; el antiguo modo tolerante es ahora `AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE`, que exige informe y no es un modo de producción; 7 casos de rechazo probados | Windows; el desplazamiento de scroll sigue pintándose en (0,0) hasta T4.10 |
| T0.5 | Parcial | La cabecera del host de texto está marcada como experimental | El bit de capacidad vive en `aether.h`, que es zona compartida: necesita tu visto bueno |
| T0.6 | Implementada, con dos rutas sin vigilar | Prueba `aether.native-surface-span-equivalence`: 20 casos dirigidos en modo estricto y 48 escenas generadas con semilla fija, en las cuatro escalas (272 comparaciones, 0 bytes distintos, mismo trabajo cobrado por tramos y por oráculo). Variante larga con `ctest -C Nightly` (2.000 escenas). Prueba de mutación reproducible en `native/scripts/span_equivalence_mutations.py`: 37 mutaciones, 37 detectadas, y 2 que esta prueba no puede ver, anotadas con su motivo | Prueba interna del núcleo para las dos rutas que la lista pública no alcanza (ver abajo); Windows |
| T0.7 | Parcial | Benchmark `aether_native_surface_render_benchmark` por la ABI pública: cinco escenas en 720p, 1080p y 4K, con estilo, layout, lista, primer cuadro, P50, P95, P99, copia del cuadro, trabajo y memoria, en JSON. El mismo fuente mide `main` y la rama. Comparador `native/scripts/bench_compare.py`. Línea base de `main` (2f920fb) y de la rama (c9e3cdd) en `native/bench/baselines/`, con su lectura en `native/bench/README.md` | El criterio de repetibilidad no se cumple en la máquina virtual compartida donde se midió: `main` repite dentro del 3 %, pero la rama varía hasta un 75 % en las escenas limitadas por memoria. Falta la línea base en una máquina dedicada y en Windows. No mide Direct2D ni Cairo (necesita el binding .NET, decisión 5 de la sección 8) ni desglosa por etapa interna del render (T1.1) |
| T0.9 | Parcial | Prueba `aether.native-surface-golden`: 14 escenas (relleno, relleno redondeado, trazo, bordes por lado, degradado, sombra, recorte redondeado, texto, sombra de texto, traslación, escala uniforme, opacidad, casos límite y una rotación que debe rechazarse) en las cuatro escalas, con hash por escena y escala e imagen sin comprimir a escala 1 en `native/tests/golden/` (unos 580 KB). Comparador con política exacta y tolerante (`native/tests/golden_image.h`, herramienta `aether_golden_diff`), probado con un byte alterado: la exacta falla y la tolerante obedece sus dos límites | No cubre todavía cada fila de la matriz de la sección 4, solo lo que hoy se pinta en modo estricto. Falta la métrica de error de cobertura en bordes. Las referencias son de Linux con GCC; sin comprobar que MSVC produce los mismos bytes. La herramienta está en `native/tests/` porque el repositorio ignora las carpetas `tools/` |
| T1.1 | Parcial | Formato del cuadro resuelto, versión 1, en `native/src/rendering/resolved/resolved_frame.h`: tablas planas (transformaciones, scrolls, recortes, degradados, recursos por identidad, glifos, pasos de filtro, trozos) y nueve tipos de operación con cabecera común de 24 bytes. Especificación y traducción de las 19 etiquetas en `docs/render-nativo-cuadro-resuelto.md`. Prueba `aether.resolved-frame`: el cuadro de muestra valida, su volcado coincide byte a byte con `tests/golden/resolved-frame-v1.txt`, un cambio de un bit en un campo cambia el volcado y 62 defectos provocados se detectan con su código; pasa en Linux con GCC 13, en Release y con ASan y UBSan. Sin compilar con MSVC. | Falta la aprobación del documento, que es parte del criterio de aceptación. Nada del núcleo usa todavía el formato (eso es T1.2), aunque los bytes por operación ya están medidos sobre cuadros reales en modo sombra (196 de media). |
| T1.2 | Parcial | Los cuatro pasos están hechos; el 3 queda detrás de una opción apagada. Paso 4: la admisión de `plan_events` consulta una tabla de capacidades del backend (`BackendCapabilities` en `native/src/rendering/resolved/backend_capabilities.h`, sin dependencias de ningún backend) en lugar de llevar los límites escritos en cada rama: densidades de píxeles, figuras y recortes redondeados, estilos de borde, límites del borde discontinuo, extensión y desenfoque de sombras, sombras de texto. La CPU publica la suya (`cpu_capabilities` en `render_kernel.h`, `software::capabilities()`); lo que no sabe pintar (transformaciones afines, radios desiguales, recortes redondeados anidados, bordes redondeados, sombras interiores o redondeadas, sombras de texto con desenfoque) figura como falso y un `static_assert` impide declararlo sin escribir su rasterizado. Quien llama puede pasar capacidades más estrechas (`software::render(store, frame, caps)`, por ejemplo las comunes a dos backends) pero nunca más amplias: el núcleo usa la intersección (`resolved::narrow`). Cada rechazo por capacidad dice cuál faltó (`Result::refused`, 17 motivos en `resolved::Refusal`), con el mismo estado, índice y trabajo que antes. El plan reutilizado entre cuadros (T2.2) guarda las capacidades con que se admitió y no se reutiliza con otras; hoy ninguna llamada de la ruta general pasa capacidades propias, así que ese caso no tiene prueba todavía. Quedan en el núcleo, porque son validez o seguridad y no capacidades, el rango de coordenadas, la rejilla de 1/64 del texto, los recursos que faltan y los presupuestos de T1.3. Medido en Linux contra el paso anterior: misma salida (estado, trabajo y suma de control) en las seis escenas a 1080p y 4K, instrucciones por cuadro entre −0,00 % y +0,01 %; 67 pruebas pasan, también con detectores de memoria; las pruebas del núcleo sin registrar dan lo mismo que antes. Prueba nueva `aether.b2-backend-capabilities`: fija la tabla de la CPU, 14 rechazos con su motivo e índice, la misma imagen con y sin tabla, 6 tablas más estrechas y una más amplia que no amplía nada; comprobado a mano que no estrechar o leer un límite escrito en el núcleo la hace fallar. Paso 3: con `AETHER_RESOLVED_PLAN=ON` la pasada de admisión (`plan_events`) recibe lo que un lector (`native/src/rendering/software/resolved_plan.h`) lee del cuadro resuelto en lugar de los eventos preparados. En Linux, 53 pruebas pasadas de las dos maneras: 1.926 planes con la misma huella (estado, índice, trabajo y lista de dibujo completa), 1.923 hechos desde el cuadro resuelto, 46.343 comandos rehechos iguales al evento original, y las imágenes de referencia y la comparación byte a byte siguen pasando con el lector activo. Es un puente: la admisión aún usa los tipos de comando de la preparación y el texto se enlaza con la tirada preparada hasta T1.6. A 1080p, mejor P50 de seis pasadas: `planos` +1,4 %, `sombras` +0,1 %, `interfaz` y `panel` dentro del ruido, `texto` +6,4 %, que supera el límite del 3 %. Contadas las instrucciones por cuadro, que no dependen del ruido (`native/scripts/bench_instructions.py`): de +0,02 % a +0,73 % en cuatro escenas y +2,86 % en `texto`. Como el criterio es el P50 en tiempo y aquí el tiempo de `texto` varía más que eso entre pasadas, la opción queda apagada hasta medir en un equipo estable. Para este paso el formato cambió: `Rect` es origen y tamaño, los nodos llevan `source` y cada evento de dibujo tiene su operación. Paso 2: `render_impl` queda partido en `plan_frame` (admisión, geometría y presupuesto; deja la lista de dibujo en `FramePlan` y no toca la superficie) y la pasada de pintado (rasterizado, capas de opacidad y confirmación del cuadro), en `native/src/rendering/software/render_kernel.h`; sin cambio de comportamiento: las imágenes de referencia y la comparación byte a byte contra el rasterizador de referencia siguen pasando en Linux, y en la escena `planos` a 1080p el P50 queda dentro del 2 % (las demás escenas varían más que eso entre pasadas en esta máquina). Paso 1: resolvedor `resolve(PreparedFrame)` en `native/src/rendering/resolved/resolve.h` y modo sombra opcional (`AETHER_RESOLVED_SHADOW`, apagado por defecto) que resuelve y valida cada cuadro que pasa por la entrada única del núcleo, venga de la lista general o de la ruta HTML directa, sin cambiar lo que se pinta. Con 51 pruebas en modo sombra (47 del render propio y 4 de interacción): 2.039 cuadros del tipo común, 1.836 aceptados por el núcleo, todos resueltos y válidos; 3 sin traducir, que el núcleo también rechaza; 48 cuadros del tipo propio de la ruta HTML directa (`InteractionPreparedFrame`, solo en pruebas) que el resolvedor no lee. Coste medido: unos 0,26 ms por cuadro en la escena `texto` a 1080p. Prueba propia `aether.resolve` en la compilación normal (cuadro de 22 comandos comprobado campo a campo y contra un volcado guardado). Sin el modo sombra, la ruta de producción no cambia. | Activar el paso 3 por defecto cuando una medida de tiempo en un equipo estable confirme que `texto` queda por debajo del 3 % (en instrucciones ya lo está), o cuando las tablas de glifos se conserven entre cuadros (T1.6 y T1.7). Paso 4: que la ruta general y la ruta HTML directa pasen las capacidades del backend elegido cuando exista la selección (T1.7), y probar entonces el plan reutilizado con capacidades distintas. El modo sombra no está en la CI. |
| T1.3 | Parcial | Segundo paso, decidido por ti el 15 dic: el tope de trabajo de la CPU crece con el objetivo. `work_limit` en `render_kernel.h` da 24 unidades por píxel del objetivo y nunca menos de los 50 millones de antes, así que hasta unos 2,08 millones de píxeles (1080p incluido) rechaza exactamente lo mismo; en 4K el tope es de 199 millones y en la superficie más grande que admite el `FrameStore` (64 MiB, por ejemplo 8192×2048) de unos 403 millones. El tope usado va en `Result::cost.limit`. Consecuencia aceptada: una página hostil puede costar hasta 4 veces el peor caso de antes en 4K y hasta 8 veces en esa superficie máxima. `panel` en 4K ya se pinta: cobra 84,0 millones, primer cuadro 88 ms y P50 2,8 ms en esta máquina, y su suma de control coincide con el rasterizado píxel a píxel de referencia (797.596). Las demás escenas dan el mismo trabajo y la misma suma de control a 1080p y 4K. La prueba de límite de la superficie (`tests/test_native_surface.c`) usaba 3 cajas a pantalla completa en 8192×2048 para pasar del tope; con el tope nuevo pinta, así que ahora usa 30 y sigue comprobando que el cuadro confirmado no cambia. `aether.b2-frame-cost` fija el tope en 200×200, 1080p y 3000×3000. Primer paso, solo la CPU: el planificador (`plan_events` en `render_kernel.h`) anota un coste neutral por tipo de operación (`FrameCost`, 18 tipos en `software_renderer.h`: píxeles del objetivo, de relleno, de trazo, de capa, de degradado, de borde, de sombra, de glifo, de imagen y de recorte, muestras de esquina y líneas de sombra) y la CPU lo convierte con su tabla (`cpu_cost_factor`) y el tope `max_work`. La tabla es la de los factores que ya se cobraban, así que se rechaza exactamente lo mismo. `Result::cost` lleva las cuentas y, si hay rechazo, el tipo que agotó el presupuesto. Prueba nueva `aether.b2-frame-cost`: en una escena con 15 tipos, cuentas por factor igual al trabajo cobrado, y cuatro rechazos que nombran su tipo; cambiar un factor o no anotar un tipo la hace fallar. Las pruebas de límite antiguas sin registrar en CMake (`test_software_*`) dan los mismos resultados que antes del cambio. Instrucciones: `escala` +0,00 %, cuadros repetidos hasta +0,5 % (copiar un resultado más grande). | El cuadro resuelto todavía no lleva el coste: lo calcula el planificador de la CPU. Falta la tabla de otro backend y medir el tiempo del peor caso admitido en 4K (T4.13). |
| T1.4 | Parcial | Primer paso: la geometría simple (rectángulo redondeado relleno y trazado, sombra de caja, recortes, transformaciones y trozos de pintura, nueve etiquetas) se traduce en un solo sitio, `translate_public_geometry` en `native/src/rendering/preparation/include/aether/rendering/preparation/public_geometry.hpp`, que usan las dos rutas (`general/general_render.cpp` y `preparation/aether_command_source.cpp`); las dos despachan una sola vez por comando con `AETHER_PUBLIC_GEOMETRY_CASES`. Misma salida en las seis escenas a 1080p y 4K; instrucciones por cuadro entre -0,55 % y +0,08 % frente a `9a7f838` (la primera versión, que devolvía un `optional` y lo movía, costaba hasta +1,24 % y se descartó). Pendiente: texto, degradados y bordes siguen con dos traducciones que no coinciden, así que no se pueden unir sin cambiar salida: la ruta general normaliza la dirección y los desplazamientos de los degradados y la de preparación no; el color medio de un degradado de texto solo existe en modo diagnóstico; la ruta general agrupa los bordes por lado; la familia por omisión es "sans-serif" solo en la ruta general; la ruta general salta el texto vacío. Cada diferencia necesita su propia decisión y una prueba que compare cuadros resueltos de las dos rutas. La tarea sigue en FAIL mientras queden dos traductores. Segundo paso, 15 dic: prueba `aether.native-surface-route-parity`, que pinta la misma lista del motor, sin texto, con `aether_surface_render` y con `aether_surface_render_with_text` en modo estricto y fija el estado de cada ruta en 20 casos. Donde las dos aceptan (8 casos: cajas, radio uniforme, borde uniforme y por lado, sombra exterior e interior, opacidad, traslación) los cuadros son idénticos byte a byte. Solo la ruta general acepta degradados (cinco casos), el recorte redondeado y la escala uniforme: la otra rechaza los degradados porque exige la prueba de origen `native_srgb_gradients`, que las listas del motor no traen, y no aplana transformaciones. Las dos rechazan, con el mismo motivo, radios por esquina y elípticos, bordes por lado con radio, sombra con radio y extensión, y el giro. Ningún caso aceptado por las dos difiere, así que unir los traductores en estos comandos solo puede convertir rechazos en aceptaciones; los cambios de salida quedan en texto y bordes agrupados por el canal privado. |
| T2.1 | Parcial | `FrameStore` conserva un segundo buffer: al confirmar, los píxeles del cuadro anterior pasan a reserva, y al descartar un cuadro su memoria también. `prepare_for_overwrite` entrega ese buffer sin borrarlo, y el núcleo lo usa porque ya borra la superficie entera; `prepare` sigue entregando el cuadro a cero (lo usa Cairo). Un cuadro fallido o cancelado no toca el confirmado: solo devuelve su memoria a la reserva. Al cambiar de tamaño la reserva se suelta. Prueba `aether.native-frame` (existía sin registrar en CMake; ahora está registrada y ampliada): mismo puntero tras varios ciclos, ninguna reserva de memoria en cuadros estables con el gancho de asignación prohibiendo reservar, descarte reciclado, `prepare` borra la memoria reutilizada, cambio de tamaño. En Linux pasan las 54 pruebas del render propio, también con ASan y UBSan sin avisos. Instrucciones por cuadro a 1080p: de -7,3 % (`sombras`) a -41,3 % (`planos`) en las cinco escenas; se quitan un memset de cuadro completo y la reserva de memoria a cero. Tiempo, mejor de tres pasadas alternadas: P50 baja en 8 de 9 medidas (`texto` 1080p +5 %, dentro del ruido); P99 baja en `planos`, `interfaz` y `texto` a 4K, y en `sombras` sale unas veces mejor y otras peor. Coste: un cuadro más de memoria mientras el tamaño no cambia (unos 8 MiB a 1080p y 32 MiB a 4K). Segundo paso, borrado parcial: el núcleo ya no borra los píxeles que un relleno opaco de la superficie raíz (fuera de toda capa, sin radio, sin hueco, sin degradado, máscara, borde, sombra ni imagen) va a escribir enteros por el camino de tramos, porque ese valor no depende del píxel previo y todo lo que pasa después sobre un píxel raíz es función de su valor; se toma la caja mayor de filas y columnas enteras. El oráculo sigue borrando la superficie entera. Pruebas nuevas: `aether.b2-clear-skip` (núcleo, con capas de opacidad y recortes: cada escena pintada tras cada otra sobre la misma superficie da los mismos bytes que sobre una nueva, 64 pares) y `aether.native-surface-clear-skip` (lista pública con fondos fraccionarios, semitransparentes, redondeados, con borde y mayores que la superficie, 81 pares). Cinco errores provocados a propósito (contar rellenos dentro de una capa, con radio, con hueco o semitransparentes, o ensanchar la caja un píxel) los detecta una de las dos. Frente a `ddae628`, instrucciones por cuadro a 1080p: `planos` -70,4 %, `interfaz` -53,3 %, `texto` -22,7 %, `panel` -10,3 %, `sombras` -7,9 %; a 4K, de -8,4 % a -73,7 %. Tiempo, mejor P50 de seis pasadas: `interfaz` 1080p de 1,77 a 1,08 ms y 4K de 6,36 a 3,96 ms, `planos` 4K de 3,63 a 2,45 ms; sumas de control iguales en las nueve combinaciones que se pintan. | Borrar también la zona que no cambia entre cuadros, que necesita regiones dañadas. Confirmar el P99 a 4K en un equipo estable. |
| T2.2 | Parcial | Primer paso, sin tocar la ABI: la ruta general (`general/general_render.cpp`) escribe la lista capturada byte a byte, con la escala, las banderas, el anfitrión de texto y su generación (que cambia con cada cara o alias nuevo) y el informe de la captura; si coincide con la del cuadro anterior en la misma superficie, pinta con el cuadro preparado y las máscaras guardadas, sin escalar, resolver texto ni preparar. Un float se compara por sus bits, así que nunca hay acierto falso. Solo se guarda un cuadro que salió bien sin reintentos de diagnóstico; si el pintado guardado falla, se repite el camino completo. El oráculo no la usa. La clave es el contenido, no la dirección de la lista: una lista nueva igual también acierta. Prueba `aether.b2-prepared-cache`: 21 cuadros en el mismo `FrameStore` frente a uno nuevo y al oráculo, bytes e informe iguales, y aciertos solo donde deben; quitar de la clave la generación, la escala, las banderas, el texto, el color de un texto o el de un relleno la hace fallar. Segundo paso: el núcleo (`software/render_kernel.h`, `PlanCache`) guarda en la ranura `CacheSlot::frame_plan` el plan de dibujo del último cuadro. La clave es una identidad que la ruta general asigna a cada lista preparada guardada (nueva en cada guardado, 0 en el oráculo), el ancho, el alto y los bits del dpi del objetivo, y la dirección y cantidad de máscaras. Si coinciden, el cuadro pinta con ese plan sin volver a planificar; si no, se descarta. Con `AETHER_RESOLVED_PLAN` no se usa, porque ahí el plan sale del cuadro resuelto. `Result::plan_reused` lo informa. La prueba pasa a 30 cuadros: reutiliza el plan donde debe, no lo reutiliza al cambiar tamaño, dpi o lista, y escenas sin texto comprueban que la identidad sola separa planos distintos; quitar de la clave la identidad, el tamaño o el dpi, o no reutilizar nunca, la hace fallar. Pendiente: la captura se sigue haciendo en cada cuadro; el criterio de PASS (0 preparaciones en la escena estática) se cumple en la ruta general. Con los dos pasos, `texto` hace 21 % menos instrucciones y `interfaz` 11 % menos en 1080p; el resto del cuadro es pintar. |
| T1.6 | Parcial | Primer paso, solo en el host de texto de la ruta general (`native/src/rendering/general/text_host.*`): las cachés de máscaras e instancias guardan el cuadro de su último uso y, entre cuadros, si pasan de su límite desalojan las usadas hace más tiempo hasta tres cuartos del límite, en vez de vaciarse enteras. Al salir una instancia salen sus máscaras, y al salir una máscara salen las líneas conservadas que la usan, para que un cuadro no mezcle dos objetos con la misma clave. Límites configurables en C++ (`set_cache_limits`; por defecto 48 MiB y 256 instancias), todavía no en la ABI. Pruebas: `aether.text-host-cache` (límite respetado tras cada cuadro, máscaras idénticas byte a byte a las de un host sin límite, misma clave y mismo objeto dentro del cuadro, la línea sale con su máscara; quitar esa última regla la hace fallar) y un bloque nuevo en `aether.native-surface-general-text` que recorre seis páginas con 360 tamaños y compara cada cuadro con un host nuevo. Medida en `native/bench/README.md` (novena). Queda: el módulo común `src/rendering/resources/` con imágenes y degradados, notificaciones para la GPU, y las notificaciones de alta y baja. Segundo paso, 15 dic: el presupuesto por cuadro cobra cada archivo de fuente una vez y no cada tamaño de letra (clave `source` de la instancia en `plan_events`, `render_kernel.h`, y en `NativeTextBudget`, `preparation/native_text_validation.h`), porque los tamaños comparten los mismos bytes. Antes un cuadro se rechazaba pasados unos 88 tamaños con DejaVu; la prueba nueva en `aether.native-surface-general-text` pinta 200 tamaños en un cuadro y falla con el código anterior. Misma salida, estado y trabajo en las seis escenas a 1080p y 4K; instrucciones sin cambio (±0,01 %). |
| T2.3 | Parcial | Sexto paso: en el núcleo (`render_kernel.h`, `plan_events`), las fuentes ya cobradas pasan de un conjunto en árbol a un vector ordenado con atajo para la última fuente, y en la ruta general la lista de dibujo se reserva con el número de eventos. La ruta HTML directa sigue sin reserva previa, porque cuenta su memoria con su propio asignador. Reservas por cuadro a 1080p: `planos` 22 a 17, `sombras` 30 a 25, `interfaz` 55 a 45, `panel` 63 a 53, `texto` 56 a 45. Instrucciones casi iguales. Quinto paso: la ruta general reserva a la vez las cuatro columnas de su lista de trabajo (`Work::reserve`), en la captura y al resolver el texto; antes solo reservaba los comandos y las otras tres crecían de una en una. Reservas por cuadro a 1080p: `planos` 64 a 22, `sombras` 72 a 30, `interfaz` 106 a 55, `panel` 114 a 63, `texto` 122 a 56. Instrucciones casi iguales (-0,01 % a -0,12 %). Lo que queda viene sobre todo de crear la lista de trabajo y el plan en cada cuadro; llegar a cero pide conservarlos entre cuadros. Cuarto paso: el conjunto que evita repetir máscaras en el cuadro (`seen` en `resolve_text`) pasa de `std::unordered_set`, que reserva un nodo por máscara, a `PointerSet` (`native/src/rendering/general/pointer_set.h`), con direccionamiento abierto y una tabla que el host conserva entre cuadros. Prueba nueva `aether.pointer-set` (mismas respuestas que `std::unordered_set` en seis rondas aleatorias y misma capacidad al reutilizarse). Reservas por cuadro a 1080p: `interfaz` 348 a 106, `panel` 356 a 114, `texto` 247 a 122. Instrucciones: `interfaz` -0,66 %, `panel` -0,12 %, `texto` -0,15 %. Quedan unas 64 a 122 por cuadro, repartidas en vectores del núcleo y de la captura. Tercer paso: el host de texto de la ruta general (`TextHost` en `native/src/rendering/general/text_host.h`) conserva entre cuadros las líneas ya colocadas (runs, máscaras que usan, tamaño y cuentas de glifos). La clave son todas las entradas de la colocación en bytes (texto, familia, peso, alineación, tamaño, espaciado, rectángulo y desplazamientos), así que la misma clave da los mismos runs. Las líneas que no se usaron en el cuadro anterior se retiran; la tabla se vacía al añadir una fuente o un alias y cuando se vacían las cachés de máscaras o instancias, y tiene un tope de 16.384 líneas. Prueba: `aether.native-surface-general-text` pinta seis cuadros seguidos con el mismo host (repetir, mover el texto 0,3 px, volver, cambiar el texto) y cada uno es idéntico byte a byte al de un host nuevo; estropear a propósito la reutilización hace fallar la prueba. Reservas por cuadro a 1080p: `texto` de 3.789 a 247, `interfaz` de 686 a 348, `panel` de 694 a 356. Instrucciones por cuadro frente al segundo paso: `texto` -9,36 %, `interfaz` -2,23 %, `panel` -0,45 %, `planos` y `sombras` igual. Memoria residente en `texto` a 1080p: unos 0,9 MiB más. Medido con el mismo cuadro repetido, que es el caso favorable; con texto que cambia en cada cuadro cada línea nueva cuesta además su clave y su entrada, sin medir. Segundo paso: la tabla de máscaras del cuadro en el núcleo (`FramePlan::lookup` en `native/src/rendering/software/render_kernel.h`) pasa de `std::map`, con un nodo por máscara, a una tabla plana ordenada (`FlatMaskLookup`) con una sola reserva; una clave repetida se detecta al ordenar, y si el bucle de admisión sale antes por límite o cancelación se mira si ya había una repetida, así que el estado devuelto es el mismo que con el árbol. Prueba nueva `aether.mask-lookup`: 24 casos (orden, máscara que falta, repetidas cerca y lejos, repetida antes y después de un límite, nula, cancelación en cada posición) con los estados que daba el árbol; pasa igual compilada contra el código anterior. Reservas por cuadro a 1080p: `interfaz` de 922 a 686, `panel` de 930 a 694, `texto` de 3.909 a 3.789. Instrucciones por cuadro frente al primer paso: `interfaz` -0,59 %, `panel` -0,12 %, `texto` +0,19 % (ordenar cuesta algo más que insertar en el árbol cuando casi todas las máscaras se usan una vez), `planos` y `sombras` igual. Primer paso, en la colocación de texto de la lista general (`place` en `native/src/rendering/general/general_render.cpp`): los vectores de trabajo por línea (tramos por cara, glifos y posiciones) se conservan entre las líneas del mismo cuadro y el vector de glifos que se entrega se reserva a su tamaño final. Reservas de memoria por cuadro a 1080p, contadas con un contador precargado de `malloc`: `texto` de 16.052 a 3.909, `interfaz` de 2.097 a 922, `panel` de 2.105 a 930; `planos` y `sombras` no cambian (64 y 72). Instrucciones por cuadro: `texto` -6,14 %, `interfaz` -1,65 %, `panel` -0,33 %, el resto igual. Salida sin cambios: las 54 pruebas del render propio pasan, imágenes de referencia incluidas, también con ASan y UBSan sin avisos. | Lo que queda en texto son el `ShapedRun` de cada línea y su copia de la cadena, que se van cuando las tablas de glifos se conserven entre cuadros (T1.6 y T1.7); además vectores de dibujos, mapas de máscaras y bloques de sombras del núcleo. Aceptación: 0 reservas por cuadro tras el calentamiento. |
| T2.5 | Parcial | Primer paso, solo el caso de daño vacío: si el núcleo reutiliza el plan de dibujo (T2.2) y el cuadro confirmado del `FrameStore` es el que se pintó (o se repitió) con ese plan, con la misma secuencia, tamaño y dpi, el cuadro nuevo es una copia de sus píxeles en lugar de un repintado (`repeat_confirmed` en `render_kernel.h`, `FrameStore::confirmed_view`). Pintar es determinista dado el plan, así que el resultado es el mismo byte a byte. `Result::paint_repeated` lo informa y el resultado lleva los contadores del pintado original. Si otra ruta confirma un cuadro en medio, la secuencia no coincide y se repinta. Prueba `aether.b2-prepared-cache`, 32 cuadros: exige copia donde debe y repintado tras un cuadro ajeno; no comparar la secuencia, o no copiar nunca, la hace fallar. Instrucciones por cuadro frente a `4a84d78` en 1080p: `planos` -72 %, `sombras` -96 %, `interfaz` -78 %, `panel` -98 %, `texto` -77 %, `escala` 0 %. Son escenas estáticas: la ganancia solo existe cuando el cuadro es idéntico al anterior. Segundo paso, 15 dic: daño parcial por filas. Cuando la preparación cambia, el núcleo guarda el plan del cuadro anterior (`PlanCache::keep_previous`) si el cuadro confirmado es el que pintó ese plan con la misma secuencia, tamaño, dpi y capacidades. `damaged_rows` compara las dos listas de dibujo: salta el prefijo y el sufijo iguales (`same_draw` compara todos los campos, degradados en profundidad, máscaras e imágenes por puntero) y une las filas de los dibujos del medio de ambas listas. Las filas fuera de esa banda se copian del cuadro confirmado y solo se limpia y pinta dentro de ella. Si el medio tiene un evento de capa, se repinta entero. `Result::partial_paint`, `damage_top` y `damage_bottom` lo informan; `--reference` lo desactiva. Prueba nueva `aether.b2-partial-damage`: 12 cambios sueltos con su banda exacta, un cuadro de otra ruta en medio y 300 cuadros al azar (203 en parcial), cada uno idéntico byte a byte al repintado entero y a un pintado desde cero. Ignorar la lista anterior, ignorar el color al comparar o no copiar las filas de fuera la hacen fallar. Medido frente a `a134749`, P50 de 60 cuadros en esta máquina: `dano_menu` (cambia el ancho de un elemento del menú) 1,63 a 0,96 ms en 1080p y 9,80 a 3,87 ms en 4K; `dano_cabecera` (mueve el título) 1,55 a 0,94 ms y 10,40 a 4,65 ms; `dano_total` (cambia el fondo de toda la página) 1,59 a 1,56 ms y 11,07 a 10,92 ms, sin ganancia, como debe. Instrucciones por cuadro, que incluyen reconstruir la lista: `dano_menu` -15,8 % en 1080p y -34,4 % en 4K, `dano_total` +0,58 % y +0,36 %. Escenas fijas: `planos` y `sombras` 0 %, `interfaz` y `panel` +0,11 % (4K +0,05 %), `texto` +0,40 % (4K +0,27 %), `escala` -0,51 % (4K -1,74 %). Sumas de control iguales.  Tercer paso, 18 dic: daño por rectángulos, con capas y con la edad del búfer; los detalles van en T5.2. `damaged_rows` desaparece. Los cuadros idénticos ya no copian el cuadro confirmado si el búfer de reserva tiene un cuadro igual: medido en 1080p frente a `4f311ca`, P50 de 40 cuadros, `planos` 0,72 a 0,006 ms, `interfaz` 0,83 a 0,036, `panel` 0,77 a 0,038, `texto` 1,07 a 0,35; en 4K `planos` 2,79 a 0,007 y `texto` 3,44 a 0,58. Mismas sumas de control. | Validar en Windows. Que el compositor (T5.3) reciba las cajas de daño para presentar solo esa parte; hoy el cuadro se publica entero. |
| T5.2 | Implementada | 18 dic. El daño se calcula por dibujo, más fino que por trozo de pintura: `damage::compare` (nuevo `native/src/rendering/software/damage.h`) alinea la lista de dibujo del cuadro anterior con la nueva (prefijo y sufijo iguales, y en medio el algoritmo de Myers sobre un hash de cada dibujo, con `same_draw` como prueba exacta), y la caja en píxeles de cada dibujo sin pareja, de los dos cuadros, entra en la región. El hash incluye la firma de las capas que encierran al dibujo y un evento de capa sin pareja daña toda la caja de la capa, así que los cambios de opacidad y de grupo dañan solo su capa. Como mucho 8 cajas disjuntas: si sobran, se juntan las que menos área añaden; si pasan del 85 % del cuadro, o el medio exige más de 256 ediciones (una cota por multiconjunto de hashes evita alinear listas que cambian casi enteras), se repinta entero. El pintado recorre cada caja como ventana: limpia y pinta solo sus columnas y filas, recorta capas, sombras, degradados y tramos a la ventana y salta los dibujos que no la tocan. Por qué es exacto: un píxel es el resultado de las operaciones que lo tocan en orden, la alineación conserva el orden y un píxel fuera de toda caja no lo toca ningún dibujo sin pareja. Edad del búfer: el `FrameStore` sabe qué cuadro confirmado guarda el búfer de reserva (`prepare_for_overwrite` con secuencia); si es el anterior al confirmado, se repinta la unión del daño anterior y el nuevo sin copiar el cuadro confirmado. Modo de verificación con `AETHER_DAMAGE_VERIFY=1`: repinta entero, compara y, si difiere, publica el entero y lo cuenta. `Result` (interno, no la ABI) informa cajas, área, verificación y edad. Prueba nueva `aether.b2-damage-rects`: 6 cambios dirigidos con sus cajas; 10.000 secuencias al azar de 4 cuadros (rellenos, trazos, sombras, degradados, bordes, recortes, grupos de opacidad anidados), cada cuadro igual byte a byte a un pintado desde cero y uno de cada 25 al oráculo, con verificación encendida: 0 diferencias, 29.850 de 40.000 cuadros parciales, 0,94 cajas de media, 14,3 % del área repintada frente a un 5,8 % que cambia de verdad, 19.817 sin copiar el confirmado; y una caja rota a propósito que la verificación detecta. Mutaciones a mano detectadas: no copiar el confirmado, no limpiar la ventana, columnas desde el borde, sin recorte de columnas, sin el daño anterior en la edad del búfer. Equivalentes (no cambian bytes): recortar la capa por columnas, la firma de capas en el hash, comparar la caja de capa, el salto de sombra en el borde y comprobar el origen del daño anterior (redundante por construcción). Escenas de banco nuevas `dano_1`, `dano_10` y `dano_100` (una rejilla de 10 x 10 con 1, 10 o 100 celdas que cambian de color); P50 frente a `4f311ca` en 1080p: 1,07 a 0,19 ms, 0,83 a 0,25 y 1,88 a 2,38; en 4K 6,05 a 0,18, 6,26 a 0,61 y 10,3 a 11,7. Con todo cambiado el tiempo queda dentro del ruido de esta máquina; en instrucciones `dano_100` sube un 2,8 % y `dano_total` un 1,3 % (el coste de comparar); `escala`, que cambia toda la lista en cada cuadro, +0,07 %. | Windows. Daño por trozo de pintura con la caja que dé el resolvedor (hoy se usa la caja de cada dibujo, que ya incluye la sombra). Presentar solo el daño (T5.3). |
| T5.4 | Parcial | 18 dic. Primer paso, sin capas y sin tocar la ABI: el scroll se detecta en la lista de dibujo. Tras calcular el daño (T5.2), si es grande, `scroll_between` (`render_kernel.h`) busca un desplazamiento entero d con el que un bloque de dibujos de la lista anterior es la nueva movida d: `same_draw_shifted` exige todos los campos iguales salvo la geometría, movida d con la suma exacta en coma flotante (las diferencias píxel menos geometría que calcula el núcleo quedan iguales bit a bit), y se descartan capas, imágenes, trazos discontinuos y sombras redondeadas sin tabla propia. Las listas se alinean con Myers tomando por iguales los dibujos iguales y los movidos d, así que las líneas que entran o salen del contenedor quedan sin pareja. Una caja de copia C (la envolvente de los dibujos movidos, antes y ahora, dentro del cuadro) se copia del cuadro confirmado en p−d, y solo se repinta donde no se puede probar que el píxel nuevo en p es el viejo en p−d: el recorte del contenedor que no se mueve, los dibujos fijos que tocan C (un relleno liso sin radios no, en su interior entero), los dibujos cambiados y los sin pareja. Se elige si repinta menos que el daño normal (con un recargo de 1/8 del área copiada); si el cuadro anterior se compuso, se prueba primero y, si repinta menos de 1/16 del cuadro, no se calcula el daño normal. `AETHER_NO_SCROLL_COMPOSE=1` lo apaga para medir. `Result` (interno) informa `scroll_composed`, `scroll_dx/dy` y el área copiada. Prueba `aether.b2-damage-rects`, parte nueva: 3.000 secuencias de 6 cuadros con contenedor (bordes a veces fraccionarios), fondo, contenido más alto que el contenedor, fijos debajo y encima, y pasos de scroll entero, fraccionario y mezclado con otros cambios; cada cuadro igual byte a byte a un pintado desde cero y uno de cada diez al oráculo, con verificación: 0 diferencias en 18.000 cuadros con la regla normal y otros 18.000 con la composición forzada siempre que es posible (10.850 compuestos). Escena de banco nueva `scroll_lista` (el registro largo del panel sube un número entero de píxeles por cuadro, 1.874 comandos): P50 7,5 a 5,6 ms en 1080p y 13,0 a 10,1 ms en 4K, P95 en 4K 14,2–15,1 a 12,4–12,8 ms; repinta de 5.000 a 28.000 píxeles por cuadro en vez de 868.000 en 1080p. Lo que queda es preparar el texto de la lista nueva y comparar, no pintar. Las demás escenas de daño, con y sin composición, dentro del ruido y con las mismas sumas de control. | Windows. Capas (T5.3): con el contenido del contenedor en una capa mayor que su ventana, el scroll no necesitaría ni lista nueva. Desplazamientos fraccionarios (hoy se repintan). Que el motor dé el desplazamiento de scroll en vez de deducirlo de la lista. Segundo paso, 19 dic.: capas dentro del bloque que se desplaza. `same_draw_shifted` acepta los eventos de capa del mismo tipo y con la misma opacidad (la caja de la capa solo acota el trabajo; lo que pinta lo deciden sus dibujos, emparejados uno a uno), y un evento de capa igual en los dos cuadros ya no daña su caja dentro de la copia (no pinta nada por sí mismo). Las capas guardadas (T5.3) que se mueven con su contenido se reutilizan movidas si sus dibujos están movidos un número entero de píxeles y su caja cabe entera en el objetivo; y una capa cuyo contenido cambia en cada cuadro deja de guardarse durante 2, 4, 8... cuadros (hasta 64), para no copiarla para nada. Pruebas: en `aether.b2-damage-rects` la parte 4 añade scroll con cambio de opacidad (con las reglas de coste se componen 2.502 de 18.000 cuadros, antes 1.649) y la parte 5 mueve grupos enteros (1.140 capas guardadas reutilizadas movidas); mismos bytes y verificación sin diferencias; dos mutaciones (no comparar la opacidad de los eventos de capa movidos, no comparar los dibujos de una capa guardada movida) la hacen fallar. Escena nueva `capa_scroll` (el registro se desplaza dentro de un panel con opacidad 0,9, con grupos): 4K de 22,4 a 13,6 ms y 1080p de 10,2 a 8,5 ms con la composición frente a `AETHER_NO_SCROLL_COMPOSE=1`. |
| T5.3 | Parcial | 19 dic. Primer paso, en el núcleo y sin tocar la ABI: capas de opacidad guardadas entre cuadros. Al cerrar una capa pintada entera en la ventana (caja sin recortar), su contenido (sus dibujos sobre transparente, antes de la opacidad) se guarda si tiene al menos 4 dibujos y 4096 píxeles. En el cuadro siguiente, si el plan es el mismo o el anterior (vivo) trae una capa con la misma caja y los mismos dibujos dentro (`same_draw`, la opacidad de la propia capa puede cambiar), se compone lo guardado con la opacidad nueva, con la misma cuenta que el cierre de capa, y se salta su contenido. Presupuesto de 64 MiB (`kept_layer_budget`): una capa de más de la mitad no se guarda y, si no cabe, se sueltan antes las menos usadas que no se usaron en el cuadro; sin memoria, no se guarda. La verificación (`AETHER_DAMAGE_VERIFY`) también corre si se usó una capa guardada y, si ve una diferencia, publica el repintado entero y suelta todas. `AETHER_NO_KEPT_LAYERS` las apaga. Prueba: parte 5 de `aether.b2-damage-rects`, un caso fijo y 2 × 3.000 secuencias al azar con cambios de opacidad (61.105 usos y, con presupuesto de 4 KiB, 877 capas soltadas), mismos bytes que el repintado entero y que el oráculo, 0 diferencias; tres mutaciones (no comparar los dibujos al pasar de plan, guardar una capa recortada por la ventana, opacidad mal compuesta) la hacen fallar. Medida (`aether_kept_layers_benchmark`, opcional): capa de 1620 × 940 con 4.000 rellenos y la opacidad cambiando en cada cuadro, 1080p, P50 de 60 cuadros: rectos de 17,3 a 8,8 ms, con radio de 43,1 a 9,0 ms, misma suma de píxeles, unos 6 MB guardados. Segundo paso, 19 dic., ABI 0.52 (elegido por el usuario): `aether_display_list_builder_set_opacity_groups` hace que la lista pública lleve `AETHER_PAINT_BEGIN/END_OPACITY_GROUP` (id, padre y opacidad; bit de capacidad 15) en lugar de multiplicar la opacidad en cada orden, con la semántica de los grupos nativos; está apagada por defecto, así que el binding .NET y cualquier otro consumidor siguen igual (el decodificador .NET rechaza esas etiquetas). Más de 8 niveles se pliegan en las órdenes. Las dos traducciones de la lista pública (`public_geometry.hpp`) los pasan a `BeginOpacity`/`EndOpacity`, así que la ruta general los pinta como capas, con identidad de cuadro, daño parcial y capas guardadas. Para que quepan en 4K, las capas del núcleo ocupan solo su caja: el plan guarda la caja de cada capa (`layer_box`, la unión de los rectángulos de sus dibujos dentro del objetivo) y el búfer de cada profundidad es el de su caja mayor (`layer_bytes`); el presupuesto de 64 MiB se comprueba con esos bytes (el oráculo sigue con capas del tamaño del objetivo). La composición de una capa usa tablas exactas (`LayerComposite`: mul(·, o) y, para píxeles opacos, mul(·, 255 − o); un píxel transparente no toca el destino), mismos bytes. Prueba nueva `aether.public-opacity-groups`: API y versión, lista sin la opción igual que antes, grupos equilibrados con ids y padres, plegado más allá de 8, semántica de grupo (en el solape de dos hijos opacos se ve solo el de arriba, sin grupos se ve el de debajo), igual al oráculo, y animación de opacidad sobre la misma superficie igual a una superficie nueva y al oráculo, con la verificación del daño sin diferencias y la capa guardada en uso. Banco: escenas `capa_opacidad` (con grupos) y `opacidad_plegada` (la misma sin grupos); con texto ligero cuestan lo mismo (1080p unos 9,5 ms las dos, 4K entre 28 y 35 ms con mucho ruido), y antes de las capas por caja la de grupos fallaba en 4K por memoria. Sin capas guardadas, `capa_opacidad` en 4K pasa de 26 a 41 ms. Pendiente: capas para scroll (T5.4), elegir la opacidad por grupo como valor animado sin reconstruir la lista, y Windows. |
| T3.1 | Parcial | Primer paso, de medida y de coste por fallo de caché. Escena nueva `escala` en el benchmark: texto que cambia de tamaño en cada cuadro, 320 tamaños. Un tamaño nuevo costaba como un cuadro en frío, y el 85 % de ese tiempo era rasterizar glifos. El núcleo de rasterizado de glifos (`native/src/rendering/text/detail/raster_kernel.h`, compartido con la ruta HTML directa) ahora prueba por fila solo las aristas que la cruzan y salta los pasos de la bisección cuya respuesta ya da una horquilla certificada de la raíz; la reserva de trabajo y lo cobrado a los presupuestos no cambian. Prueba `aether.glyph-raster-exact` contra una copia congelada del núcleo anterior (mismas máscaras byte a byte; en una pasada con todos los glifos de DejaVu Sans y Bold, ocho tamaños y seis fases, 1.689.120 máscaras iguales). A 1080p: `escala` P50 de 44,5 a 17,6 ms y P95 de 71,9 a 27,9 ms; primer cuadro de `texto` de 40,3 a 20,5 ms. Medida en `native/bench/README.md` (décima). Segundo paso, de pintado: el núcleo (`render_kernel.h`, `render_frame`) pinta cada píxel de un glifo con cuatro tablas de 256 entradas por color y alfa (alfa resultante y los tres canales ya multiplicados), en vez de cuatro multiplicaciones por píxel; la mezcla con el fondo es la misma operación de `blend_pixel`, así que la salida es idéntica. Se guardan cuatro tablas por cuadro, indexadas por color y alfa. Medida en la duodécima entrada de `native/bench/README.md`. Dos mutaciones nuevas en `span_equivalence_mutations.py` (reutilizar la tabla de otro color, mezclar el alfa con otro canal) y ambas se detectan. | La caché no aguanta una vuelta en ciclo por más de unos 100 tamaños: cada glifo se guarda en 64 fases de subpíxel. Reducir las fases cambiaría píxeles, así que queda pendiente de decisión. Falta la caché común de recursos (T1.6) y la tasa de aciertos en el informe. |
| T4.1 | Parcial | En la ruta general (`general/general_render.cpp`), sin tocar el núcleo: cada ámbito `PUSH_TRANSFORM` que no es traslación ni escala uniforme se pinta aparte en una capa local con el mismo pipeline (recursivo hasta 8 niveles) y se remuestrea a imágenes en píxeles enteros del dispositivo (teselas de 2048, sin las del todo transparentes). Giros de 90, 180 y 270 grados, reflejos y traspuestas, también con escala uniforme, copian texel a texel con los centros alineados; el resto se pinta al doble de su escala y se filtra con 2×2 muestras bilineales por píxel. Un ámbito anidado en el nivel superior de otro se compone en una sola matriz, con un solo remuestreo. Escala 0 y matrices degeneradas no pintan nada, como en CSS. La capa tiene un presupuesto de 4 Mpx: si no cabe baja su resolución, y si ni así cabe el modo estricto rechaza con `LIMIT_EXCEEDED` y el diagnóstico la omite. Un ámbito igual al del cuadro anterior en la misma superficie (comandos con sus índices, matriz, recorte, host de texto y su generación) se reutiliza ya remuestreado, con las mismas imágenes, así que el núcleo también ve que no cambió. Prueba `aether.native-surface-affine` (1.491 comprobaciones): 6 figuras con 7 matrices exactas, 3 orígenes fraccionarios y 2 escalas, iguales byte a byte a la figura dibujada ya girada, salvo los bordes de dos colores, donde el núcleo no parte la unión igual al girarla y la diferencia queda en las uniones y en 16 como mucho; giros cada 15 grados y de 7,3, sesgos, escalas por eje y reflejos con error de cobertura en el contorno, centroide y masa por debajo de 1/16 de píxel frente a la cobertura exacta; texto girado; anidados, recortes, escala 0, una capa mayor que el presupuesto y medio fuera de la superficie; estricto igual a diagnóstico; reutilización con bytes y trabajo iguales a los de una superficie nueva. La escena `rotacion` de las imágenes de referencia pasa de rechazo a pintada (revisada a ojo); `general-text` y `route-parity` actualizadas, porque giro, sesgo y escala por eje ya se pintan. Medido en esta máquina, un panel de 750×470 con texto girado 8 grados en 1080p: unos 50 ms por cuadro si el panel cambia (capa 4 ms, remuestreo 21 ms, el resto lo gasta el núcleo dibujando la imagen) y unos 25 ms si no cambia y otra parte de la página sí. | Velocidad: el núcleo dibuja una imagen 1:1 en enteros por su camino bilineal general (unas 400 instrucciones por píxel); un camino rápido en `render_kernel.h`, zona de la sesión principal, quitaría casi todo ese resto. Al hacer scroll la matriz cambia y el ámbito no se reutiliza. Un ámbito anidado dentro de un recorte u opacidad del de fuera se remuestrea dos veces. `aether_surface_render` y la ruta HTML directa siguen rechazando los giros. Windows. |
| T4.2 | Parcial | Primer paso, 15 dic: rellenos de color con radios distintos por esquina y elípticos, en las dos rutas. El núcleo (`render_kernel.h`) guarda los ocho radios en el dibujo; los tramos de cada fila excluyen las cajas de esquina que la tocan (`corners_central`) y solo los píxeles de esas cajas se muestrean (16×16, `corners_area`), con la elipse exacta por esquina. Admisión: la tabla de capacidades gana `non_uniform_fills`; se exige que los radios quepan según la regla CSS (suma de lados contiguos no mayor que el lado) y se rechaza bajo un recorte redondeado. Pruebas: `aether.b2-elliptic-fill` (400 figuras al azar, camino rápido y referencia byte a byte iguales, error máximo 6 de 255 frente a una verdad independiente de 256×256, simetrías y caso circular igual al radio uniforme; cuatro mutaciones del núcleo la hacen fallar), capacidades (pinta, rechaza sin la capacidad, con trazo, con radios que no caben y bajo recorte), paridad entre rutas (10 casos idénticos, antes 8). Escenas de siempre: instrucciones sin cambio (±0,01 %) y sumas de control iguales frente a `a38e54e`. Coste: escena nueva `radios_esquina` frente a `radios` (mismas cajas, radio uniforme), primer cuadro mediana de 7 ejecuciones 6,7 a 10,3 ms en 1080p y 30,1 a 40,7 ms en 4K; los cuadros siguientes repiten el plan y no cambian. Segundo paso, 15 dic: recortes con esos radios (`overflow` con `border-radius` desigual). `CurvedClip` guarda las esquinas; todo lo que ya respetaba un recorte redondeado (rellenos, rellenos con radios desiguales, degradados, trazos, texto e imágenes) pasa por `clip_contains`, `central` y `clip_central_pixels`, que eligen la forma. Capacidad `non_uniform_clips`; se rechaza anidado en otro recorte curvo y con radios que no caben. El modo de diagnóstico de la ruta general ya no aproxima con el radio menor los rellenos y recortes que la CPU pinta exactos (antes lo hacía incluso tras el primer paso). Pruebas: `aether.b2-elliptic-fill` gana 200 recortes al azar contra la verdad y 200 figuras dentro (eliptica, uniforme y eliptica bajo uniforme), más degradado y trazo bajo recorte eliptico, todo igual byte a byte entre tramos y referencia, error máximo 6 de 255; tres mutaciones del recorte la hacen fallar. La prueba de texto general compara tramos y referencia en una hoja con radios por esquina y recorte con texto, sin nada aproximado; la de paridad suma un caso de recorte (11 idénticos). Escenas de siempre: sumas de control iguales; instrucciones entre -0,01 % y +0,05 % (`escala`, que replanifica cada cuadro). `radios_esquina` ya incluye el panel recortado; primer cuadro 6,8 a 10,2 ms en 1080p y 31,3 a 40,2 ms en 4K frente a `radios`. Tercer paso, 15 dic: degradados lineales con esos radios. La figura del degradado va como un `CurvedClip` (`draw_shape`), y el predicado interior, los tramos y las 256 muestras de borde usan `central`, `clip_central_pixels` y `clip_contains`, así que el cargo previo y el pintado siguen usando el mismo predicado. Capacidad `non_uniform_gradients`; se rechaza sin ella y con radios que no caben; el modo de diagnóstico ya no los aproxima. Pruebas: `aether.b2-elliptic-fill` gana 200 degradados al azar (vertical, horizontal y oblicuos, paradas duras, transparencia, solos o bajo recorte uniforme o eliptico) iguales byte a byte entre tramos y referencia, y la cobertura de un degradado de un color contra la verdad en 199.048 píxeles, error máximo 5 de 255; tres mutaciones (muestras de borde, tramo o predicado interior sin las esquinas) la hacen fallar. `aether.backend-capabilities` cubre pintado, bajo recorte desigual, sin capacidad y radios que no caben; la paridad de rutas gana `degradado_por_esquina`. Escenas nuevas `degradados_radio` y `degradados_esquina` (mismas cajas con degradados); escenas de siempre con sumas de control iguales e instrucciones entre +0,00 % y +0,12 % frente a `a38e54e`. Cuarto paso, 15 dic: trazos (y por tanto bordes de un solo color) con esos radios. Como con radio uniforme, la esquina exterior es la de la línea central más medio grosor y la interior la de la línea central menos medio grosor, nunca negativa; una esquina con un radio 0 es recta. El dibujo guarda las esquinas interiores (`inner_corners`) y el hueco se resta con `corners_area`, `corners_central` y `joint_area`. Capacidad `non_uniform_strokes`; se rechaza sin ella y cuando las esquinas interiores no caben en el hueco (la figura ya no sería la de CSS), y el modo de diagnóstico sigue aproximando solo ese caso. Pruebas: `aether.b2-elliptic-fill` gana 240 trazos al azar (221 aceptados y 19 rechazados justo cuando no caben), iguales entre tramos y referencia solos y bajo recorte, y la corona contra la verdad también bajo un recorte que pisa sus esquinas, 357.936 píxeles, error máximo 8 de 255; una mutación que ignora las esquinas interiores en `joint_area` y otra que no suma medio grosor fuera la hacen fallar (quitar `corners_central` del hueco no cambia nada: la caja de esquina interior siempre cae dentro de la exterior). Capacidades, paridad (`borde_por_esquina`, 12 casos idénticos) y el texto de la ruta general (borde y degradado por esquina sin aproximar; el caso rechazado pasa a un borde grueso cuyas esquinas interiores no caben). Escenas nuevas `bordes_radio` y `bordes_esquina`; escenas de siempre con sumas de control iguales e instrucciones entre -0,01 % y +0,08 % frente a `a38e54e`. Quinto paso, 15 dic: bordes con color y grosor distintos por lado y radios (uniformes, por esquina o elípticos), solo con lados sólidos. El anillo es la figura exterior (radios exteriores) menos la interior (radios interiores del motor: el exterior menos el grosor del lado de ese eje). El reparto entre lados es el de los bordes rectos: fuera de la caja interior, `border_math::owner`; dentro solo quedan las cajas de esquina del hueco, y ahí decide la misma diagonal de la esquina exterior a la interior, prolongada (`rounded_border_owner`). CSS deja libre la forma exacta de esa transición; esta es la de los bordes rectos llevada a la curva, no la de un navegador concreto. Capacidad `rounded_borders` (antes prohibida por un `static_assert`); se rechaza sin ella, con un lado discontinuo, con radios que no caben y bajo un recorte redondeado. La ruta general deja el grupo al núcleo en lugar de aproximarlo en diagnóstico, y un borde uniforme con radio no mayor que medio grosor ya no se convierte en un trazo de esquina recta. Pruebas: `aether.b2-elliptic-fill` gana 160 bordes al azar (143 pintados y 17 rechazados justo cuando el hueco no admite sus radios o queda vacío), iguales entre tramos y referencia, la cobertura contra la verdad en 184.103 píxeles con error máximo 8 de 255, los cuatro lados pintados por separado suman el anillo (diferencia máxima 1 de 255) y una esquina fija comprueba el reparto por la diagonal; seis mutaciones (sin la figura exterior, hueco sin esquinas, diagonal al revés, tramo del hueco o tramo exterior sin esquinas, lado de grosor 0 que se pierde) la hacen fallar. Capacidades, paridad (`borde_lado_radio` y `borde_lado_esquina` pasan a pintarse en las dos rutas, 14 casos idénticos). Escenas nuevas `bordes_lados` y `bordes_lados_esquina` (logo, menú y tarjetas; con la cabecera y el panel el modelo de coste de los bordes por lado, 1024 por píxel del anillo, pasa del tope a 1080p también con esquinas rectas). Primer cuadro, mediana de 7 ejecuciones: 1080p 6,4 ms con esquinas rectas y 26,5 con radios, 4K 26,1 y 105,3; los cuadros siguientes no cambian. La prueba sin registrar `test_software_border_group` exigía rechazar radios de 1 px; ahora exige rechazar radios que no caben. Escenas de siempre con sumas de control iguales e instrucciones entre -0,01 % y +0,08 % frente a `a38e54e`. Sexto paso, 15 dic: el coste de los bordes por lado, con o sin radios. Antes se cobraba cada píxel del anillo como uno muestreado (1024 unidades), aunque la pasada por tramos pinta sin muestrear el interior de cada banda; una página con bordes por lado en sus cinco clases de caja se rechazaba a 1080p y a 4K, también con esquinas rectas. Ahora `quick_border_pixels` cuenta por filas los píxeles enteros que se resuelven sin muestrear: los del hueco y los del interior de banda de un lado sólido o ausente (fuera de la caja interior en sentido estricto, entre las prolongaciones de sus lados, donde las diagonales de las esquinas no cortan, y fuera de las cajas de esquina exteriores si hay radios); solo el resto se cobra como muestreado. Para que el cobro no dependa de la pasada (la prueba de equivalencia exige el mismo trabajo por tramos y por el oráculo), el oráculo usa el mismo atajo (`band_side`): en esos píxeles suma 256 veces el color del lado sin buscar el lado de cada muestra, que es el mismo resultado. Salida idéntica: sumas de control iguales en todas las escenas y en las de bordes por lado frente al quinto paso. Prueba: `aether.b2-elliptic-fill` gana 600 grupos al azar (coordenadas en octavos y arbitrarias, grosores 0, enteros o fraccionarios, lados discontinuos o ausentes, recortados o no): la cuenta por filas coincide con la cuenta píxel a píxel (153.236 píxeles de banda y 597.639 de hueco) y en cada píxel de banda las 256 muestras son del lado esperado para los tramos y para el oráculo (39 millones de muestras); tres mutaciones (banda superior sin el límite de las verticales en la cuenta o en `band_side`, atajo del oráculo sin las esquinas exteriores) la hacen fallar. Además, con un contador temporal que aborta si el pintado muestrea un píxel no cobrado, pasaron las 91 pruebas y las escenas del benchmark. Trabajo cobrado: `bordes_lados` de 39,4 a 6,8 millones en 1080p y de 157,7 a 27,1 en 4K; `bordes_lados_esquina` de 45,3 a 18,5 y de 181,3 a 74,2 (ahí pesan las muestras de las esquinas). Escenas nuevas `bordes_lados_todas` y `bordes_lados_todas_esquina`, con los mismos bordes en las cinco clases de caja: antes rechazadas, ahora se pintan (primer cuadro 6,3 y 30,3 ms en 1080p, 31,2 y 137,2 ms en 4K; siguientes 0,6 a 0,7 ms en 1080p). Tiempos de las demás escenas de bordes sin cambio medible (diferencias dentro del ruido de esta máquina, unos ±15 %); instrucciones de las escenas de siempre entre -0,01 % y +0,08 %. La prueba sin registrar `test_software_border_group` exigía rechazar 2000 copias de su grupo; con el cobro nuevo caben y pasa a 4000. Séptimo paso, 15 dic: sombras exteriores con radios uniformes, por esquina y elípticos (antes, rechazo `BOX_SHADOW_ROUNDED`). La sombra es la figura S (la caja con la extensión y el desplazamiento, con los radios de la regla de CSS para la extensión, `spread_radii`) convolucionada con una gaussiana de σ = desenfoque/2 y pintada fuera de la caja B, que es su hueco. Nuevo `rendering/software/rounded_shadow.h`: S es el rectángulo menos cuatro muescas de esquina; la parte rectangular es el producto de dos funciones de error, como antes, y cada muesca se integra por cuadratura de Gauss-Legendre de 16 nodos en tramos de 3σ a lo largo de su borde, hasta 7σ; con desenfoque 0 las esquinas de S y de B se muestrean en 16×16, como los rellenos con radios. Cada píxel sabe qué parte de B le toca: entero fuera, entero dentro (se resta el rectángulo) o cortado por un arco de B, que se muestrea en 16×16 subceldas. Los valores que solo dependen de la fila o de la columna se guardan por fila y por columna, y dos esquinas con los mismos radios y la misma zona comparten sus tablas en ese eje (las posiciones de los nodos se calculan relativas al centro de la elipse para que las simétricas den exactamente los mismos números). El plan cuenta exactamente las evaluaciones y términos que hará el pintado (`shadow_corner_evaluations`, 32 unidades; `shadow_corner_terms`, 1; las subceldas como `corner_samples`) y rechaza con `shadow_extent` una figura cuyas tablas pasarían de 4 millones de números. Precisión frente a la cobertura integrada en ángulo, en 30 casos: error máximo 6,3e-07 en píxeles con el hueco rectangular, 2,2e-07 sin hueco y 2,2e-07 con arco de B; con desenfoque 0, a 0,031 del muestreo 64×64. Probado: nueva `aether.rounded-shadow` (120 figuras al azar: lo cobrado es igual a lo evaluado al pintar en orden de filas, y recorrer cada fila al revés da los mismos valores; 12 figuras frente a la integral, error por debajo de 2e-6), `aether.native-surface-span-equivalence` con sombras con radios en las escenas al azar y un caso dirigido de cuatro sombras a las cuatro escalas, `aether.frame-cost`, `aether.backend-capabilities`, la paridad entre capturas y el texto de la ruta general. Mutaciones: quitar el reinicio de la caché al cambiar de fila o cobrar las filas por píxel hace fallar `aether.rounded-shadow`; dos nuevas del guion de equivalencia (la fila de esquina salta lo que queda bajo la caja, el tramo pinta la esquina como rectángulo) las detecta la equivalencia, y tres del guion que habían dejado de encontrar su código tras el segundo paso (esquinas de un recorte redondeado tratadas como interior en relleno, degradado y glifos) vuelven a aplicarse y se detectan. La prueba sin registrar `test_software_shadow` exigía rechazar una sombra con radios de 1 px; ahora exige rechazar radios que no caben (sigue parando después, en la cancelación, como antes de este paso). La sombra del binding Direct2D no es una referencia: apila 17 rellenos redondeados con alfa decreciente hasta 1,5 veces el desenfoque, no deja hueco bajo la caja y su interior queda a la mitad del alfa; el render propio sigue la definición de CSS. Coste: escenas nuevas `sombras_radio` y `sombras_esquina` (las sombras de `sombras` con los radios de `radios` y `radios_esquina`), antes rechazadas, ahora se pintan: trabajo 36,3 y 47,9 millones en 1080p, 115,9 y 138,9 en 4K (tope 50 y 199). El primer cuadro es caro (vigesimosexta medida de `native/bench/README.md`); los siguientes reutilizan el plan. Escenas de siempre: mismo trabajo y suma de control. Octavo paso, 15 dic: bordes discontinuos con radios uniformes, por esquina y elípticos, también mezclados con lados sólidos (antes, rechazo `border_radii`). Nuevo `rendering/software/rounded_dash.h`: la regla de los discontinuos rectos (n = max(1, redondeo(L / 6t)) periodos, trazo donde |u / periodo − redondeo| < 1/4) se aplica a lo largo del contorno exterior medido en longitud de arco. Cada esquina es un cuarto de elipse; la parte de cada lado acaba donde la recta del vértice exterior al interior, la misma que reparte las muestras entre lados (`rounded_border_owner`), corta la elipse. Una muestra de esquina mide la longitud de arco hasta su ángulo paramétrico (tabla de 33 nodos por esquina con Gauss-Legendre de 8 puntos, más 4 puntos desde el nodo anterior). Con esquinas rectas la regla es la de `border_math::dash`. Un lado más grueso que el radio de su esquina lleva las muestras que quedan más allá del centro de la elipse al extremo del cuarto; está escrito en la cabecera y las dos rutas lo comparten. Capacidad `rounded_dashed_borders`. Coste: tipo nuevo `dash_arc_pixels`, 256×32 unidades por píxel; medido aparte, una muestra de esquina cuesta unos 72 ns frente a 3,3 ns del discontinuo recto. Se cobran solo los píxeles de las cajas de esquina que pueden tener una muestra que mida arco (`ArcCharge`: fuera de la elipse exterior o dentro del hueco no la tienen); en 120 grupos al azar, 37.957 píxeles cobrados para 32.052 que la necesitan. Pruebas: nueva `aether.rounded-dash` (longitud de arco frente a una integral densa, error máximo 5,4e-9 px; corte sobre la recta de reparto; posición 0 y longitud del lado en los cortes, continuidad, y radios cero iguales a `border_math::dash`; 120 grupos al azar pintados píxel a píxel contra una definición escrita aparte en la prueba, 0 píxeles distintos, tramos iguales al oráculo y mismo trabajo; cada píxel que mide arco está cobrado y el núcleo cobra la suma de `ArcCharge`; posición frente a la integral densa, error máximo 4,1e-7 px). Ocho mutaciones (oráculo con el discontinuo recto, corte con los ejes cambiados, arco sin el tramo desde el nodo, signo de la posición, dos del cobro, el núcleo sin cobrar y la tabla sin apretar) la hacen fallar. `aether.backend-capabilities` (pinta con un lado o todos discontinuos, rechaza sin la capacidad), `aether.b2-frame-cost` (el tipo nuevo en la escena), `aether.b2-elliptic-fill` (antes exigía el rechazo) y un caso dirigido en `aether.native-surface-span-equivalence` (uniforme, elíptico con lados mezclados, lado más grueso que su radio y bajo recorte redondeado, a las cuatro escalas). La equivalencia no detecta un cambio en la definición, porque las dos rutas mandan esos píxeles al oráculo; eso lo cubre `aether.rounded-dash`. Escenas nuevas `bordes_discontinuos`, `discontinuos_radio` y `discontinuos_esquina` (bordes discontinuos de 2 px en las tarjetas). Es caro: el anillo discontinuo se muestrea entero (1024 unidades por píxel, ya antes de este paso) y `discontinuos_radio` se rechaza por presupuesto en 1080p; en 4K se pinta (vigesimoctava medida). Escenas de siempre: mismo trabajo y suma de control. Noveno paso, 15 dic: discontinuos rápidos. En el interior de banda de un lado discontinuo (las 256 muestras son de ese lado) y dentro de su tramo recto, la posición de cada muestra depende solo de la coordenada a lo largo del lado (`border_math::dash` usa solo x o solo y, y `rounded_dash::position` fuera de las esquinas también). Bastan 16 evaluaciones, una por columna (o fila) de muestras, y sumar el color 16 × encendidas veces: es la misma suma, con términos iguales, que hace el oráculo muestra a muestra, así que los bytes no cambian. Las dos rutas usan el atajo: el oráculo en los píxeles de `band_side`, la ruta por tramos donde `uniform_border_owner` da un lado discontinuo, con el color guardado por lado y número de columnas encendidas (17 por lado, sin inicializar la tabla en cada dibujo). Tipo de coste nuevo `dash_band_pixels`, 16×4 unidades por píxel (medido aparte, 60 ns por píxel; con el factor del arco, unos 2,25 ns por unidad, 64 unidades son unos 144 ns); `border_edge_pixels` cobra el resto del anillo. Pruebas: `aether.rounded-dash` gana un punto 8 (el recuento del atajo, píxel a píxel con una definición escrita aparte, también bajo un recorte con radios distintos por esquina, donde solo cuentan los píxeles centrales al recorte; `border_edge_pixels` = anillo − atajos − banda discontinua; mismos bytes y trabajo por las dos rutas). Ocho mutaciones (muestra sin el medio píxel, 15 muestras por columna, color sin mirar las columnas, memo que no distingue columnas, rango del lado derecho, recuento sin el recorte, cobro sin restar la banda y lados verticales medidos en x) la hacen fallar. Medidas (vigesimonovena): primer cuadro de `bordes_discontinuos` en 1080p de 74,4 a 8,0 ms y trabajo de 23,1 a 7,6 millones de unidades; `discontinuos_esquina` de 99,8 a 37,6 ms; `discontinuos_radio` ya se pinta en 1080p (43,4 ms). Lo que queda caro son las muestras de esquina (72 ns cada una). Décimo paso, 16 dic: las sombras con radio ya no calculan los píxeles que quedan enteros bajo la caja. En una fila que toca una esquina, `inside_hole(y)` da las columnas cuyo píxel cae entero dentro de la caja B en sus dos filas límite (con el mismo margen de redondeo que usa `cover`); ahí la sombra no cuenta, así que la cobertura es 0 exacta y el píxel no pinta. Los tramos saltan esas columnas dentro del tramo central del recorte, y en el resto la rama por píxel da el mismo 0; el oráculo hace lo mismo. El plan resta esos píxeles, con sus ventanas, del trabajo de la esquina. Prueba: en las 120 figuras de `aether.rounded-shadow`, 302.221 píxeles se resuelven sin `cover` y, llamándola igualmente para todos, el resultado es idéntico byte a byte (0 exacto); los términos contados al pintar más los que se calculan y no se usan suman lo que dice el plan (153.341.556). 12 mutaciones detectadas: 9 a mano en `rounded_shadow.h` (solo borde superior, sin margen, también sin desenfoque, columna corrida a cada lado, plan sin resta, resta sin ventana de fila o de columnas, resta de la fila entera) y 3 en la prueba de tramos. Una primera forma con `if` para elegir el tramo a saltar subía las sombras rectas un 0,4 % en instrucciones; con la forma final quedan iguales. Medidas (trigésima segunda medida en `native/bench/README.md`): primer cuadro de `sombras_radio` en 1080p de 708,3 a 495,8 millones de instrucciones (-30 %) y de 43,0 a 30,7 ms; sumas de control iguales en las 29 escenas (antes ponía 32 por un error de recuento). Pendiente: cobertura analítica en lugar del muestreo, esquinas de un discontinuo sin muestrear (un píxel cuyas cuatro esquinas caen en el mismo trazo o hueco), sombras `inset`, el coste del primer cuadro con degradados, esquinas curvas y sombras con radios (en estas queda `cover` en los píxeles del borde de B, y las tablas de cada muesca tienen rango numérico bajo, de 10 a 30, y se podrían comprimir), y `sombras_radio_recorte_esquina` en 1080p, que aún pide más de 50 millones de unidades y se rechaza. Undécimo paso, 16 dic: sombras con radio repetidas. Cuando ningún píxel de una sombra con radio suma celdas del recorte (no hay recorte curvo, todas sus filas son centrales o el cálculo con el recorte no cuenta ninguno), el plan la calcula en coordenadas locales, con origen en su primer píxel, y guarda una clave de 31 números (fuente, caja y rectángulo pintado locales, σ, tamaño en píxeles y los ocho radios de la figura y del hueco). Otra sombra con la misma clave, bit a bit, usa las mismas tablas: el pintado las conserva vivas (hasta 8 a la vez y dentro del tope de memoria de las tablas) y las suelta tras el último dibujo que las usa. Las tablas guardan además el valor de cada píxel de arco ya integrado por subceldas, así que una repetición no evalúa funciones de error ni subceldas: hace los términos de cada píxel de zona y una búsqueda por píxel de arco, y eso es lo que se le cobra. Las coordenadas locales no son una aproximación, pero cambian los números de entrada: en 3,1 millones de píxeles al azar con orígenes de hasta 4000, la mayor diferencia frente a las tablas absolutas fue 1,3e-13 y ningún byte cambió; en las 32 escenas, mismos píxeles en 720p y 1080p. Prueba nueva `aether.shadow-repeated`: 260 escenas al azar con copias de una tarjeta movidas en píxeles enteros, a veces con un cambio (desenfoque, extensión, desplazamiento, un radio o la posición fraccionaria) y la mitad bajo un recorte con radios, pintadas por tramos con y sin reutilización y por el oráculo: mismos bytes, mismo trabajo entre rutas, evaluaciones hechas iguales a las cobradas y términos hechos no mayores que los cobrados; 200 escenas bajo una ventana rectangular que corta el soporte por los cuatro lados, donde una copia que solo cambia el desenfoque, el desplazamiento entero o la caja respecto de su sombra no puede usar tablas ajenas; 160 pares de copias enteras donde lo cobrado a la segunda es exactamente lo que hace. 19 mutaciones a mano: 18 detectadas; la otra (quitar los radios de la figura de la clave) es equivalente, porque salen de los del hueco y de la extensión, que ya están en la clave. Una primera versión de la prueba dejaba vivas cinco (cuatro partes de la clave y el cobro de términos); la ventana y los pares las detectan. Medidas en la cuadragésima segunda medida de `native/bench/README.md`: `sombras_radio_recorte_esquina` ya se pinta en 1080p (42,4 millones de unidades). Pendiente: cobertura analítica en lugar del muestreo, esquinas de un discontinuo sin muestrear, sombras `inset`, el coste del primer cuadro con degradados y esquinas curvas, y reutilizar las tablas de sombras iguales que el recorte corta (ahí la clave tendría que incluir el recorte). Duodécimo paso, 17 dic: píxeles de degradado enteros dentro de una esquina curva. Un píxel de borde de un degradado bajo una figura o un recorte con radio pasa a interior si sus cuatro esquinas caen dentro de la figura y de cada recorte con radio de la cadena (`box_within`: cajas de al menos 1/64 de píxel, radios que caben en su caja, figuras convexas, así que las cuatro esquinas dentro implican la caja entera); entonces se pinta con una muestra de color si no cruza una parada, o con 256 muestras sin la prueba de pertenencia por muestra si la cruza (`gradient_edge_sums`, fuera de línea para no tocar el píxel del oráculo que comparten los bordes). El plan cuenta esos píxeles igual que el pintado, de modo que el coste baja con el trabajo: `degradados_radio` de 49,3 a 31,3 millones de unidades en 1080p y de 900 a 475 millones de instrucciones en 720p, mismos bytes en todas las escenas (medidas en `native/bench/README.md`, cuadragésima tercera). Prueba `aether.gradient-whole-corners`: 4000 recortes al azar (uno o dos niveles, uniformes o elípticos) con 40 cajas cerca de sus esquinas, donde ninguna caja afirmada puede tener una de sus 256 muestras fuera y se exigen al menos 5000 afirmadas en zona de esquina; y 400 escenas al azar (hasta dos recortes con radio, de uno a tres degradados horizontales, verticales u oblicuos con paradas duras, opacidad y rectángulos fraccionarios) pintadas cuatro veces, por tramos y por oráculo, con y sin el atajo: mismos estados, mismos bytes en los cuatro, mismos costes entre tramos y oráculo, la suma de píxeles interiores y de borde igual con y sin el atajo, los de borde nunca más con él, y menos muestras de color con el atajo cuando mueve píxeles. Pendiente: cobertura analítica en lugar del muestreo, esquinas de un discontinuo sin muestrear, sombras `inset`, los píxeles de degradado que cruzan una parada (aún 256 muestras), y reutilizar las tablas de sombras iguales que el recorte corta. Decimotercer paso, 17 dic: cortes de trazo por esquina en los discontinuos con radios. Al planear, cada esquina de un lado discontinuo busca por bisección (64 pasos sobre `arc`) los ángulos donde la regla pasa de trazo a hueco y guarda, por intervalo, el estado en su punto medio (`rounded_dash::Cuts`). Una muestra de esquina compara su dirección con los cortes (búsqueda binaria, dos productos por corte); si queda a más de un margen de todos, el intervalo decide, y si no va a la regla exacta (`dash_exact`, que sigue siendo la definición). El margen de cada esquina sale del salto de su tabla de arco frente a la cuadratura (`cut_margin`); una esquina sin margen útil (elipses muy aplastadas) no tiene cortes y todo va a la regla exacta. Solo se calculan para lados discontinuos. Coste: tipos nuevos `dash_cut_pixels` (cada píxel de esquina, 4 unidades por muestra) y `dash_cut_evaluations` (64 por corte más una por intervalo, 32 unidades cada una); `dash_arc_pixels` cobra solo los píxeles que `ArcCharge::exact` no puede resolver con los cortes (una caja de píxel cuyas cuatro esquinas no caen en el mismo intervalo). Prueba nueva `aether.rounded-dash-cuts`: 360 grupos al azar (radios por esquina, elípticos hasta 1:10⁶, grosores y estilos mezclados): en una malla densa, cortes iguales a la regla exacta (18,9 millones de muestras); junto a cada corte, a 0, 0,5, 0,75, 0,99, 1,01, 2, 10 y 1000 márgenes, por debajo de 0,99 va a la regla exacta (1,3 millones); las cajas de píxel que `box_decided` afirma, resueltas en un intervalo (621.077 de 885.126); 88 grupos pintados por tramos y por oráculo, con y sin cortes, con los mismos bytes (114 millones comparados), el mismo cobro y menos de un tercio de píxeles de arco con cortes (27.442 frente a 104.499); y, con los cortes elegidos en la prueba, todo píxel con una muestra sin resolver está cobrado como arco (4.465 de 104.499 revisados). 23 mutaciones a mano, 23 detectadas. Medidas en la cuadragésima cuarta medida de `native/bench/README.md`: `discontinuos_radio` −31 % y `discontinuos_esquina` −32 % de instrucciones, primer cuadro en 1080p de 55,6 a 29,3 ms y de 42,9 a 20,6 ms, mismos bytes en las 32 escenas. Pendiente: cobertura analítica en lugar del muestreo, sombras `inset`, los píxeles de degradado que cruzan una parada, reutilizar las tablas de sombras iguales que el recorte corta, y quitar la búsqueda por muestra en los píxeles de esquina que `box_decided` ya resuelve (hoy solo se ahorra el arco). Decimocuarto paso, 17 dic: esquinas de discontinuo decididas una vez por píxel. `rounded_dash::box_state` da el estado común de un píxel cuyas muestras van todas a la misma esquina y cuyas cuatro esquinas caen en un mismo intervalo de los cortes; `corner_box`, si las 256 muestras son de ese lado, salta el píxel apagado o lo suma como un sólido si está encendido (mismos términos y orden que el bucle; `dash_box_shade`, fuera de línea). La prueba `aether.rounded-dash-cuts` compara cada caja que `box_state` afirma con la regla exacta en sus 256 muestras (349.515 encendidas y 176.356 apagadas de 933.349, con cajas a caballo del final del tramo recto) y pinta 44 grupos trasladados una fracción de píxel con y sin cortes, con los mismos bytes. 13 mutaciones a mano: 11 detectadas; las otras 2 son equivalentes porque solo hay cortes en las esquinas redondas de lados discontinuos. Medidas en la cuadragésima quinta medida de `native/bench/README.md`: `discontinuos_radio` −16 % y `discontinuos_esquina` −11 % de instrucciones, mismos bytes; las sombras suben hasta +0,26 % de instrucciones por la asignación de registros de `render_frame`, con tiempos dentro del ruido. Pendiente: cobertura analítica en lugar del muestreo, sombras `inset`, los píxeles de degradado que cruzan una parada, reutilizar las tablas de sombras iguales que el recorte corta, y que el cobro de los discontinuos con radios baje con los píxeles que `box_state` decide. Decimoquinto paso, 17 dic: bordes rectos con estilos. En un grupo sin radios con algún lado punteado o por capas (doble, ranura, cresta, interior, exterior), los píxeles de borde fuera de la banda ya no pasan por el bucle general de 256 muestras de `render_frame`: van a `straight_styled_sums` (entrada por `corner_sums` con el tono `box_straight`, sin rama nueva en el bucle), que hace las mismas pruebas en el mismo orden pero guarda por lado el término de capa de cada subfila o subcolumna y, en el punteado sin discos, los dos cuadrados de la prueba del disco (`border_math::dot_terms`, mismas operaciones que `dot`). Un píxel de degradado entero con eje vertical u horizontal calcula sus 16 muestras distintas una vez (`gradient_axis_sums`). Prueba nueva `aether.straight-border-styles`: 420 grupos rectos al azar (coordenadas fraccionarias, en octavos y en medios píxeles, estilos mezclados, alfa parcial, traslaciones, recortes con radios y uno de cada cuatro todo punteado) pintados por tramos y por oráculo con y sin el atajo, mismos bytes en 780 pintados; `dot` igual a `dot_terms` en 294.400 muestras con 4.142 empates exactos; 600 esquinas punteadas recortadas; 160 grupos con radios donde el interruptor no puede cambiar nada; y contadores que exigen que el atajo se use (1,37 millones de píxeles y 205 millones de muestras punteadas). 18 mutaciones a mano: 17 detectadas; la otra (banda sin exigir el píxel entero) es equivalente, porque solo afirma que todas las muestras son de ese lado. Medidas en la cuadragésima sexta medida de `native/bench/README.md`: `bordes_estilos` −24 % de instrucciones y primer cuadro en 1080p de 49,3 a 28,7 ms, degradados con radio −2 %, mismos bytes en las 32 escenas; las demás escenas de bordes suben como mucho +0,17 % de instrucciones, con tiempos dentro del ruido. El cobro de esos píxeles no cambia. Pendiente: cobertura analítica en lugar del muestreo, sombras `inset`, los píxeles de degradado que cruzan una parada, reutilizar las tablas de sombras iguales que el recorte corta, que el cobro de los discontinuos con radios baje con los píxeles que `box_state` decide, y que el de los bordes rectos con estilos baje con lo que ahora cuestan. Decimosexto paso, 17 dic: bordes con radios con lados doble, groove o ridge. En un píxel de esquina cuyo tono no decide `shade_rounded_block` y que puede tener una muestra de esos lados, `corner_box` pone el tono `box_rounded_styled` y `corner_sums` lo manda a `rounded_styled_sums`: el mismo bucle de 256 muestras que `render_frame` (mismas pruebas, mismo lado, misma suma y orden), con los tres contornos intermedios de `shade_rounded` calculados una vez por píxel (`border_math::rounded_insets`, `inside`, `shade_rounded_with`) en lugar de en cada muestra. `render_frame` no cambia. Prueba nueva `aether.rounded-border-styles`: `inside` igual a `inside_inset` y `shade_rounded_with` igual a `shade_rounded` en 900.000 muestras de grupos al azar (180.000 sobre límites exactos: profundidad en el umbral, centros y puntos de las elipses, radios menores que el grosor); 360 grupos con radios por esquina y elípticos, estilos mezclados, alfa parcial, traslaciones y recortes redondeados pintados por tramos y por oráculo con y sin el atajo, mismos bytes en 692 pinturas; el atajo resuelve 432.262 píxeles y 35,6 millones de muestras con contorno, y nunca entra en un grupo sin esos lados; y la decisión de `corner_box`, píxel a píxel, es justo la esperada (136.157 píxeles al atajo, 310.704 con tono decidido que siguen en `corner_uniform_sums`). 20 mutaciones a mano, 20 detectadas. Medidas en la cuadragésima séptima medida de `native/bench/README.md`: `bordes_estilos_radio` −11,0 % y `bordes_punteado_radio` −6,4 % de instrucciones, mismos bytes en las 32 escenas; las demás escenas entre −0,22 % y +0,07 %.; primer cuadro de `bordes_estilos_radio` en 1080p de 28,0 a 26,2 ms (720p de 26,1 a 22,6), controles dentro del ruido tras repetirlos. El cobro no cambia. Pendiente: lo mismo que tras el decimoquinto paso; en las esquinas con estilos aún se busca el lado de cada muestra (`rounded_border_owner`) y se prueban sus esquinas. Decimoséptimo paso, 17 dic: sombras con radio sin calcular lo que da cero. En una fila especial, `Tables::cover` toma una vez por fila el tramo llano (`plain_span`: el mayor hueco del dibujo sin zonas de muesca activas ni cajas de esquina de B, con un píxel de margen) y en él devuelve `rect` sin calcular; `notch` salta la parte en B cuando la columna o la fila del píxel no toca B (0 exacto), con los demás términos en el mismo orden. Prueba nueva `aether.shadow-plain-rows`: en 600 figuras al azar, 6.209.352 coberturas iguales bit a bit con los dos atajos, sin ninguno, con cada uno y en otro orden de filas y columnas; en todo el tramo llano `cover` sin atajo devuelve `rect` (391.627 píxeles, 218.465 con cobertura no nula); 599 tablas vueltas a formar para otra figura dan lo mismo que unas nuevas; 230 escenas pintadas por tramos y por oráculo con los mismos bytes, trabajo y evaluaciones con y sin atajos. 19 mutaciones a mano, 17 detectadas; las 2 vivas son equivalentes (quitar solo el reinicio del tramo en `shape`, porque `fill` también lo reinicia, y la igualdad en el borde de B, donde la parte en B es 0). Medidas en la cuadragésima octava medida de `native/bench/README.md`: instrucciones −7,2 % a −9,3 % en las cuatro escenas de sombras con radio, mismos bytes en las 32 escenas; las sombras rectangulares suben +0,16 % a +0,26 % por un efecto del compilador en `render_frame`; primer cuadro de `sombras_esquina` en 1080p de 30,6 a 27,8 ms y en 4K de 97,2 a 84,7 ms; `sombras_recorte_esquina` queda +2,9 % en 1080p con rangos solapados, sin descartarlo. El cobro no cambia. Pendiente: lo mismo que tras el decimosexto paso; en las zonas de muesca el coste sigue siendo `sampled_cover` y las tablas de cada sombra bajo un recorte no se reutilizan. Decimoctavo paso, 17 dic: el interior de banda de los estilos con capas (doble, groove, ridge, inset, outset) recuerda por fila o columna sus cuatro sumas, que no cambian a lo largo de la fila (lados de arriba y abajo) o de la columna (izquierda y derecha) dentro de un dibujo; la clave es dibujo, banda y los dos bordes de la banda, y si no coincide se calcula igual que antes. `bordes_estilos_radio` −18,0 % de instrucciones, `bordes_estilos` −12,4 %, `bordes_punteado_radio` −1,4 %; bytes iguales en 64 comparaciones; prueba `aether.layered-band-memo` con 768 cuadros iguales con y sin la tabla, también con lados de más de 64 píxeles. Queda: el dueño de cada muestra en las esquinas con estilo (`rounded_border_owner`) y `uniform_border_owner` siguen calculándose por muestra. Decimonoveno paso, 18 dic: en las esquinas con estilo, lado y tono se deciden por bloques de 4x4 muestras con las mismas pruebas exactas que por píxel, y lo que el bloque no decide se calcula muestra a muestra como antes; `bordes_estilos_radio` −3,05 % y `bordes_punteado_radio` −2,28 % de instrucciones, cuatro escenas de bordes con esquina suben hasta +0,064 % porque el compilador deja de integrar `rounded_uniform_owner`; sin mejora medida en tiempo; bytes iguales en 64 comparaciones; prueba `aether.rounded-styled-blocks` con 716 pinturas iguales con bloques y sin ellos. Queda: `corner_uniform_sums` y el coste fijo del bucle de muestras de `rounded_styled_sums`. Vigésimo paso, 19 dic: en los píxeles de borde de un degradado oblicuo, `RampCursor` calcula el eje una vez, los términos de cada subfila y subcolumna una vez, reutiliza el tramo de la muestra anterior cuando `upper_bound` daría el mismo y guarda los productos de color de cada tramo; mismas operaciones en el mismo orden, bits iguales. `degradados_radio` −10,43 % y `degradados_esquina` −10,98 % de instrucciones; tiempo sin mejora medida con claridad (máquina ruidosa); bytes iguales en 64 comparaciones; prueba `aether.ramp-cursor` con 9,8 millones de muestras iguales bit a bit y 400 escenas iguales con el cursor y sin él. Queda: la prueba de figura por muestra en los píxeles de borde de degradados y el coste fijo del bucle de 256 muestras. Vigésimo primer paso, 20 dic: `rounded_area`, `corners_area` y `joint_area` cuentan sus 256 muestras con lo que solo depende de la subcolumna o de la subfila calculado una vez (`CircleGrid`, `CornerGrid`, `ClipGrid`), mismas operaciones y bits iguales; 20 escenas bajan (`bordes_radio` −13,78 %, `bordes_esquina` −11,23 %, `recortes_anidados` −4,14 %) y 13 suben como mucho +0,086 % de instrucciones; mejora medida en tiempo en `bordes_radio`, `bordes_esquina` y `recortes_anidados`; bytes iguales en 66 comparaciones; prueba `aether.grid-coverage`. En los píxeles de borde de los degradados la misma rejilla no compensa y no se usa. Vigésimo segundo paso, 21 dic: sombras de caja con desenfoque entre 0 y 1 px. Antes el estricto las rechazaba (`BOX_SHADOW_RANGE`) y el diagnóstico las pintaba sin desenfoque. Por debajo de σ = 1/2 la integral por eje (`shadow_math::integral`) va en forma cerrada con la primitiva de Φ (Ψ(t) = tΦ(t)+φ(t)); la cuadratura de 16 nodos sobre el píxel fallaba con σ pequeña (0,82 niveles de 255 con desenfoque 1/16). Con desenfoque 1 o más la integral es bit a bit la de antes, así que esas sombras no cambian; las tablas de las sombras con radio ya escalaban con σ. La tabla de la CPU pasa a `shadow_min_blur = 0` (la GPU sigue en 1 y la tabla común toma el mayor). Una sombra con radios grandes y poco desenfoque que pasa del tope de sus tablas ya se rechazaba (`shadow_extent`, también con desenfoque 1,5 en una elipse de 180×56); ahora la ruta general lo informa como `BOX_SHADOW_RANGE` en vez de motivo genérico. Prueba nueva `aether.shadow-small-blur`: integral por eje frente a Simpson en long double (960 casos con σ de 0,005 a 0,4999, error máximo 1,1e-13; 20.000 con σ ≥ 1/2 iguales bit a bit a la cuadratura anterior), 8 sombras rectangulares pintadas frente a la verdad separable (error máximo medio nivel, el redondeo a 8 bits) y 24 figuras con radios y σ de 0,03 a 0,45 frente a la muesca integrada por ángulo (error máximo 9,6e-08). Caso dirigido nuevo en la prueba de tramos (88 comparaciones dirigidas, todas en estricto). Bytes iguales en las 33 escenas en 720p y 1080p (66 comparaciones), que solo usan desenfoque 12 px. |
| T4.3 | Parcial | Las sombras exteriores con radios se hicieron en T4.2 (séptimo paso); aquí queda lo demás. Primer paso, solo coste, sin cobertura nueva: sombras exteriores y rectangulares. En el núcleo (`render_kernel.h`, `render_frame`), por tramos, una fila cuya parte excluida es igual a su total ya no recorre las columnas en las que pasa lo mismo, porque allí la cobertura es 0 exacto y el píxel no se pinta (es la zona bajo la caja, donde la sombra exterior no se ve). El resto de píxeles pasa por las mismas tablas por color que los glifos, y la comprobación numérica por píxel se quita porque las columnas y filas ya acotadas a [0,1] con la parte excluida menor o igual que el total la garantizan (con `-ffp-contract=off`); el oráculo la conserva. Salida idéntica. Escena `sombras` a 4K de 24,4 a 12,7 ms de P50: aún no baja de 8,3 ms, el umbral de esta tarea, y lo que queda es la integral de los bordes y la mezcla. Tres mutaciones nuevas en `span_equivalence_mutations.py`, todas detectadas. Segundo paso: las integrales de borde de cada sombra (16 `erfc` por píxel de borde) se guardan entre cuadros por eje, con la geometría del eje y el desenfoque como clave bit a bit, en una caché de 4 MiB como máximo (`software/shadow_axis_cache.h`) que cuelga del `FrameStore` de la superficie mientras no exista el gestor de recursos de T1.6; al empezar un cuadro sale lo que el cuadro anterior no usó, y lo que no cabe se calcula como antes. Solo la usa la ruta por tramos; el oráculo calcula siempre. El código de la caché y el cálculo de los ejes van fuera de línea, porque dentro del núcleo el compilador dejaba de integrar otras funciones y el texto subía un 1,7 % sin tener sombras. Pruebas nuevas: `aether.b2-shadow-cache` (144 secuencias en el mismo `FrameStore` frente a uno nuevo; quitar de la clave el desenfoque o un solo borde de la caja excluida la hace fallar), `aether.native-surface-shadow-cache` (22 cuadros por la ABI pública frente a superficie nueva y oráculo) y `aether.shadow-axis-cache` (clave exacta, desalojo y presupuesto). | Sombras con radio, extensión, interiores y desenfoque amplio, que es el objeto de la tarea |
| T4.4 | Parcial | Primer paso, 16 dic: estilos `dotted`, `double`, `groove`, `ridge`, `inset` y `outset` en lados rectos (antes, rechazo `border_style`). Cada muestra del anillo sigue siendo del lado que da `border_math::owner` (las diagonales de las esquinas); después el estilo decide si pinta y con qué tono (`border_math::shade`): `double` pinta el tercio exterior y el interior de su grosor; `groove` y `ridge` parten el grosor por la mitad y oscurecen (×0,65) o aclaran (×1,35) cada mitad según el lado, `inset` y `outset` oscurecen arriba e izquierda o abajo y derecha. Factores y umbrales (doble desde 3 px, relieve desde 2 px; por debajo, sólido) son los de los bindings de Direct2D y Cairo. `dotted` usa puntos redondos de diámetro igual al grosor, el primero y el último centrados en los extremos del lado y el resto repartidos con la regla del discontinuo propio (n = max(1, redondeo((L − t) / 2t)) huecos), así que en cada esquina los dos lados forman un solo punto; los bindings pintan cuadrados. Con radios estos seis se rechazan con `border_radii`, nunca como sólido. Por tramos, sus píxeles van al oráculo (256 muestras) y se cobran como muestreados (`border_edge_pixels`). Pruebas: nueva `aether.b2-border-styles` (381 grupos al azar con coordenadas fraccionarias, grosores distintos por lado, alguno a 0 o bajo los umbrales, colores translúcidos y lados ausentes: tramos y oráculo iguales, y los dos iguales byte a byte a una referencia escrita aparte, con su propio reparto por profundidad relativa y los estilos descritos como figuras; comprobaciones directas del hueco del doble, los tonos de groove, ridge, inset y outset, 9 puntos y 8 huecos en un lado, puntos redondos y punto de esquina entero, umbrales iguales a sólido byte a byte; rechazo con radios y tramos iguales al oráculo bajo un recorte redondeado). Doce mutaciones a mano (radio y número de puntos, profundidad del punto, tercio del doble, umbrales, mitad oscura, factor, inset invertido, profundidad de un lado, color sin tope, interior de banda como sólido) la hacen fallar. Un caso dirigido nuevo en `aether.native-surface-span-equivalence` (los seis estilos con grosores fraccionarios bajo un recorte con radios por esquina, a las cuatro escalas) y una mutación nueva en su guion (el tramo pinta estos estilos como sólidos), detectada. `aether.b2-backend-capabilities` y `aether.native-surface-general-text` pasan del rechazo al pintado; esta última gana una hoja con los seis estilos y texto bajo recorte, tramos iguales al oráculo y nada aproximado. Escena nueva `bordes_estilos` (tarjetas con un estilo por lado, menú `inset` y logo `outset`): en 720p se pinta, primer cuadro 171,3 ms (mediana de 5) y 2.464 millones de instrucciones, 39,1 millones de unidades; en 1080p y 4K se rechaza por presupuesto. Las 29 escenas anteriores: mismo trabajo y misma suma de control en 720p y 1080p frente a `919ac0c`. Pendiente tras el primer paso: caminos rápidos, radios y juntas en diagonal de doble y relieve con grosores distintos. Segundo paso, 16 dic: caminos rápidos. En lados rectos la profundidad de los lados de arriba y abajo solo depende de y, y la de los laterales solo de x; así que en un píxel de interior de banda de `double`, `groove`, `ridge`, `inset` y `outset` el oráculo calcula 16 tonos (uno por fila o columna de muestras, en las mismas posiciones de muestra) y los suma en el mismo orden que el muestreo, con lo que el resultado es el mismo byte a byte. En `dotted`, `border_math::dot_block` decide de forma exacta si las 256 muestras del píxel caen todas en un mismo punto (256) o fuera de todos (0): si la primera y la última posición a lo largo del lado eligen centros distintos devuelve −1, y si no compara la distancia máxima y mínima al centro con el radio, que es monótona en cada eje. Los demás píxeles (el borde de cada punto) siguen muestreándose. Estos píxeles se cobran como banda resuelta (`dash_band_pixels`, 64 unidades) y no como muestreados (1024). `aether.b2-border-styles` gana una comprobación de cobro con un recuento propio píxel a píxel (las bandas por profundidad, enteras; el punteado, cuando la primera y la última columna eligen el mismo punto de la lista de la referencia y los extremos quedan todos dentro o todos fuera): `dash_band_pixels` y `border_edge_pixels` iguales al recuento en tramos y oráculo; 328.119 píxeles de banda resueltos sin muestrear, del punteado 36.251 de 49.364. Diez mutaciones a mano nuevas (tono de la fila siguiente, color sin tope, márgenes de dentro y fuera del punto, sin mirar que los extremos elijan el mismo punto, profundidad que cruza el centro, profundidad del extremo final tomada en la fila inicial, y tres en el recuento) la hacen fallar; otras dos eran equivalentes y no cuentan (cambiar qué índice suma cada muestra solo cambia el orden de una suma de los mismos términos; una comprobación redundante). `bordes_estilos`: misma suma de control en 720p; primer cuadro de 171,3 a 56,9 ms (mediana de 5), 2.464 a 774 millones de instrucciones, 39,1 a 12,6 millones de unidades; ahora también se pinta en 1080p (72,7 ms, 17,1 millones de unidades) y 4K (205,3 ms, 55,3 millones). Las 29 escenas anteriores, iguales. Pendiente tras el segundo paso: radios y juntas en diagonal de doble y relieve con grosores distintos; el borde de cada punto aún se muestrea. Tercer paso, 16 dic: `double`, `groove`, `ridge`, `inset` y `outset` con radios por esquina y elípticos (capacidad nueva `rounded_layered_borders`; antes, rechazo `border_radii`). Cada muestra sigue siendo del lado que da `rounded_border_owner`. El doble y el relieve parten el anillo por contornos redondeados intermedios, como los navegadores: la caja exterior encogida un tercio, dos tercios o la mitad del grosor de cada lado, con cada radio exterior menos lo que encoge el lado que lo acorta, sin bajar de 0 (la regla de CSS que da el contorno interior con el grosor entero; `border_math::inside_inset` y `shade_rounded`). En un lado recto ese contorno es la misma comparación de profundidad que sin radios, así que el interior de banda (fuera de las cajas de esquina) usa el mismo atajo de 16 tonos y se cobra igual. `inset` y `outset` solo dependen del lado. El punteado con radios sigue rechazado con `border_radii`. Pruebas: `aether.b2-border-styles` gana 200 grupos al azar con radios por esquina, circulares, elípticos o cero (tramos = oráculo = una referencia aparte que describe el anillo con elipses normalizadas, reparte las esquinas del hueco por profundidad relativa y parte por contornos propios) y comprobaciones en una esquina circular (el hueco del doble y las dos mitades de groove y ridge siguen la curva); nueve mutaciones a mano (radio acortado con el grosor del otro lado, dos veces; centro de esquina cambiado; sin la elipse; contorno interior del doble a la mitad; mitad oscura invertida; umbral del doble; el oráculo con el tono de lados rectos; admitir el punteado) la hacen fallar, y otras dos resultaron equivalentes (un radio negativo sin tope deja la esquina recta igual que con tope; dos tercios escritos de otra forma). `aether.b2-backend-capabilities` pinta los cinco con radios y los rechaza sin la capacidad; caso dirigido nuevo en `aether.native-surface-span-equivalence` y hoja nueva en `aether.native-surface-general-text` (nada aproximado). Escena nueva `bordes_estilos_radio`. Cuarto paso, 16 dic: `dotted` con radios por esquina y elípticos (capacidad nueva `rounded_dotted_borders`; antes, rechazo `border_radii`). Cada punto es un disco de diámetro igual al grosor del lado, con el centro en la línea media: el contorno exterior encogido medio grosor de cada lado, con radios max(0, r − w/2). El recorrido de cada lado va de ancla a ancla: en una esquina recta, a medio grosor del vértice exterior (la regla de `border_math::dot`, sin cambios); en una esquina curva cuya línea media también lo es, el punto donde la recta del vértice exterior al interior (la de `rounded_border_owner`) corta la elipse media; en una esquina curva cuya línea media no lo es, el vértice encogido. Con S la longitud (arcos más tramo recto), n = max(1, round(S/2t)) y centros en k·S/n; los de esquina se colocan por longitud de arco (bisección sobre las tablas de `rounded_dash`) y se cobran como `dot_centers` (nuevo tipo de coste); los del tramo recto salen de la fórmula. Un lado con sus dos esquinas rectas usa `border_math::dot` sin cambios y da los mismos bytes que sin radios. La banda (interior fuera de las cajas de esquina) usa el mismo atajo exacto que el punteado recto con los discos de `rounded_dot` (`rounded_dot::block`). Rechazos: tramo recto negativo (esquinas que se pisan en la línea media, que con los radios interiores de CSS no ocurre; hasta unos ulp de la caja cuenta como cero, para círculos con `border-radius:50%`) con `border_radii`; más de 4096 tramos por lado o grosor menor de 1/64 con `dashed_border`, como el discontinuo. Pruebas: `aether.b2-border-styles` gana 200 grupos al azar de punteado con radios mezclado con otros estilos (tramos = oráculo = una referencia aparte que mide el arco con una poligonal de 20 000 segmentos por esquina y parte por bisección; 231 píxeles dudosos de 6 millones, cerca de un umbral), el cobro de `dot_centers` y de `dash_band_pixels` contado aparte, y comprobaciones en una esquina circular; trece mutaciones a mano (paso con 3t; disco de radio t; tramo recto sin mirar la esquina final; bloque con dos candidatos como lleno; ancla con el grosor del lado; arco de la esquina inicial con el signo cambiado; línea media con los radios exteriores; línea de centros a t; esquina final al revés; cobro con uno de más; muestras pintadas como sólido; banda sin los discos; sin el rechazo de esquinas que se pisan) la hacen fallar, y una resultó equivalente (ordenar centros que ya salen en orden). `aether.b2-backend-capabilities` pinta el punteado con radios y círculos punteados con coordenadas fraccionarias, y rechaza sin la capacidad, finísimo y con esquinas que se pisan; caso dirigido nuevo en `aether.native-surface-span-equivalence`, hoja nueva en `aether.native-surface-general-text` (nada aproximado) y escena nueva `bordes_punteado_radio`. Medida: la escena se pinta en los tres tamaños, 182 ms de primer cuadro en 720p, la más cara de las de bordes, porque las cajas de esquina del punteado y el borde de cada punto se muestrean enteros (trigésima sexta medida). Quinto paso, 16 dic, solo pruebas: las juntas de doble y relieve con grosores distintos en esquinas rectas ya eran las de los navegadores, sin cambiar código. En una esquina recta, la diagonal que reparte las muestras va del vértice exterior al interior, y el vértice de cada caja encogida (un tercio, dos tercios o la mitad de cada grosor) cae en ella, porque las dos fracciones son la misma; así que partir por profundidad relativa de cada lado y partir por contornos intermedios dan las mismas franjas. `aether.b2-border-styles` lo comprueba con una referencia más: en los 381 grupos al azar sin radios, el doble y el relieve partidos por contornos intermedios dan los mismos bytes que el núcleo (78 esquinas rectas entre doble o relieve con grosores que difieren más de medio píxel). Con esto, lo que emite CSS ya no tiene rechazos por estilo de borde (quedan los de presupuesto y los de geometría que CSS no produce). Sexto paso, 16 dic: tres atajos exactos en el oráculo de bordes, que es también el que pintan los tramos. (1) Huecos del punteado: si todos los lados que pueden poseer alguna muestra del píxel son punteados y ningún disco de ninguno llega a sus muestras, el píxel no se toca. Lados posibles: aquellos cuyo cuadrilátero de `owner` no queda entero fuera de las cuatro muestras extremas (las funciones de arista son monótonas en x y en y también en coma flotante) y, con radios, los dos de cada esquina del hueco que `rounded_border_owner` puede usar dentro de la caja interior. (2) En el interior de banda (`band_side`) las 256 muestras son del lado `band` y están dentro del anillo, así que el bucle de muestras ya no busca el lado ni prueba las esquinas en cada una. (3) Píxel de banda punteado a caballo de un solo disco (`rounded_dot::only`): la prueba del disco se separa en columnas y filas, con las mismas operaciones y el mismo orden de suma. Mismos bytes en todo: `aether.b2-border-styles` añade 95 grupos punteados con radios pintados bajo una traslación frente a la referencia del grupo movido a mano, 306 grupos de punteado de 1 px con radio 1 o 2 donde hay píxeles de banda con dos discos candidatos (26), y una caja con un radio interior que ocupa todo el ancho y el lado derecho sólido. El cobro no cambia: estos píxeles siguen contándose como muestreados (`border_edge_pixels`), así que el trabajo y el presupuesto son los mismos. Al crecer el bucle, GCC dejó de poner en línea `corner_inside` y `border_math::owner` y otras escenas de bordes subieron cerca de un 4 % de instrucciones; ahora se fuerzan en línea (`AETHER_KERNEL_INLINE` en `border_math.h`) y el atajo de huecos solo se mira en bordes con algún lado punteado (`Draw::dotted`). Medida en la trigésima séptima medida del README. Sigue parcial: falta la métrica de tiempo por lado y los atajos de abajo. Séptimo paso, 16 dic: la cobertura de figuras con radios por esquina (`corners_area`, que usan rellenos, trazos, sombras, recortes y el contorno de los bordes) ya no cuenta 256 muestras en los píxeles de caja de esquina que quedan enteros dentro o enteros fuera. Basta mirar, por esquina, la muestra extrema más cercana al vértice (si no queda cortada, ninguna lo queda) y la más lejana (si queda cortada, todas lo quedan): las coordenadas de las muestras crecen con su índice y el valor de `in_ellipse` crece hacia el vértice, ambas cosas también en coma flotante. Mismo resultado bit a bit y el mismo contador de píxeles muestreados; `aether.elliptic-fill` lo compara con el bucle de 256 muestras en 354.894 píxeles (49.553 enteros dentro, 11.280 enteros fuera y 9.016 parciales en cajas de esquina). Medida en la trigésima octava medida del README. Octavo paso, 16 dic: en los píxeles de caja de esquina de un borde con radios que pinta el oráculo (punteado, doble, relieve, discontinuo y lados distintos con radios), lo que el bucle de 256 muestras probaba en cada una se decide una vez por píxel cuando es igual en todas (`corner_box`): ninguna muestra cortada por las esquinas exteriores, ninguna dentro de la figura interior y un mismo lado para todas (`rounded_uniform_owner`, que mira las cuatro muestras extremas: el reparto por cajas de esquina y la diagonal de cada esquina son monótonos en cada coordenada). Si ninguna muestra tiene lado, el píxel queda igual sin recorrerlas. Lo que sigue siendo por muestra (el tono de `shade_rounded`, los discos del punteado, la posición del discontinuo) no cambia, así que el resultado es el mismo bit a bit. `aether.b2-border-styles` gana una parte 6e: en 120 grupos al azar con radios interiores por esquina y elípticos, lados de grosor 0 y desplazamientos fraccionarios, cuando `rounded_uniform_owner` da un lado (108.507 píxeles, 28.720 en cajas de esquina) o ninguno (183.559) es el de `rounded_border_owner` en las 256 muestras; 45.868 píxeles mixtos. 12 mutaciones a mano detectadas (muestra lejana o cercana cambiadas, tres esquinas, caja interior con el borde equivocado, sin lado tomado de los mixtos, sin comprobar la esquina o el interior de la caja, radio de otra esquina, diagonal estricta, sin comparar las cuatro muestras, lado anterior al revés, hueco interior ignorado); una más era equivalente (el código 1 no llega al bucle porque ese caso sale antes). Medida en la trigésima novena medida del README. Noveno paso, 16 dic: en esas cajas, el tono del doble y del relieve se decide una vez por píxel cuando las muestras extremas lo fijan, con prueba exacta contra las 256 muestras; `bordes_estilos_radio` −19 % de instrucciones y de 43,2 a 35,4 ms en 720p; el discontinuo con radios sube 0,18 a 0,27 % de instrucciones por reparto de registros. Décimo paso, 16 dic: en esas cajas, los discos de un lado común punteado se deciden una vez por píxel (ninguno, uno entero o un solo disco candidato), con prueba bit a bit contra el bucle de muestras, también en muestras justo en el borde del disco; `bordes_punteado_radio` −27 % de instrucciones y de 45,1 a 29,4 ms en 1080p, las otras 31 escenas sin cambio. Pendiente: el cobro aún no refleja los atajos del punteado en las cajas de esquina. | Cajas de esquina del punteado y del relieve con radios; cobro de los atajos del punteado; tiempo por lado |
| T4.5 | Parcial | Falta solo lo que el motor no emite (radial, cónico y repetición). Texto con degradado, 22 dic, rama `render-nativo-texto-efectos`: la ruta general pinta `DRAW_TEXT_GRADIENT` con el degradado recortado por las máscaras de los glifos, sin color medio en ningún sitio (tampoco en el módulo .NET, que ahora escribe el comando entero). El efecto se calcula una vez al resolver el texto (`general/text_effects.h`) y entra en el cuadro como baldosas BGRA8 alineadas a píxel, que la CPU copia y la GPU lleva a su atlas de imágenes: los mismos bytes en los dos. Prueba `aether.text-effects`: como mucho 1/255 de la evaluación exacta a escala 1, 1,25 y 2, también girado, bajo recorte con radio y con decoraciones. | El motor emite un comando por palabra, así que el degradado empieza de nuevo en cada una (con Direct2D pasa igual); en un navegador cubre la caja entera del elemento. Hace falta un cambio en el constructor de la lista. |
| T4.8 | Implementada | 22 dic, rama `render-nativo-texto-efectos`. Sombra de texto con desenfoque hasta 8.192 px: la tinta de la línea (glifos y decoraciones) por la gaussiana de sigma igual a la mitad del desenfoque, con la misma definición que la sombra de caja. Entra en el cuadro como baldosas A8, que la CPU pinta como glifos y la GPU lleva a su atlas de glifos. Convolución directa hasta sigma 8 y sobre una rejilla más gruesa por encima. Prueba `aether.text-effects`: 0,00013 de error máximo contra la integral exacta y como mucho 1/255 en el cuadro, de 0,5 a 70 px. Caché por contenido en cada superficie (64 MiB): desplazar no recalcula. Panel de 40 tarjetas con los dos efectos en la CPU: 28,0 ms a 1080p frente a 26,2 sin ellos, y 96,1 frente a 89,6 en 4K. | Medida en la GTX 1650 SUPER. Aparte, en la misma rama: las letras de más de 128 px de dispositivo (y las de muchas aristas, desde bastante menos) ya no desaparecen; el host las rasteriza en baldosas de 256 px, solo las que se ven (`TextHost::mask_tiles`, prueba `aether.text-large`). |
| T4.6 | Parcial | La ruta general pinta `DRAW_BACKGROUND_IMAGE` (también el que emite `<img>`) con la geometría que resuelve el motor, usando los píxeles del almacén de imágenes público (`aether_image_store_*` en `aether_text_host.h`, experimental: crear, añadir codificada o en píxeles BGRA premultiplicados, quitar, contar y el adaptador de tamaño para el builder) que recibe `aether_surface_render_with_images()`; `render_with_text` queda igual. Cambiar o quitar una imagen entre cuadros es seguro: las cachés del cuadro y de las capas afines retienen las imágenes de origen, que identifican por dirección. Valida rectángulos y opacidad. Las imágenes que se reducen más de 1,25 veces se promedian por área (filtro de caja exacto con cobertura fraccionaria, guardado dentro del cuadro); las demás usan el bilineal del núcleo. Sin registro, sin la fuente o sin geometría resuelta se rechaza con el motivo `background_image` como antes, y el diagnóstico la omite. Prueba `aether.native-surface-background-general` (665 comprobaciones): 216 combinaciones de `background-size` (auto, cover, contain, px, %), `background-position` y `background-repeat` (repeat, no-repeat, repeat-x, repeat-y, space, round), donde cada píxel cubierto por una tesela es opaco, cada píxel fuera de todas es transparente y 624 teselas sin escalar copian la imagen texel a texel, todo igual al oráculo byte a byte; reducción 4 veces igual al promedio de cada bloque (±1); los tres rechazos; `<img>`, opacidad, escala 2 y una imagen girada 90 grados. Prueba C de consumidor externo `aether.native-surface-image-store` (1593 comprobaciones): contrato del almacén, rechazo sin almacén, tesela exacta, 24 cambios de imagen entre cuadros con la misma lista, imagen girada que cambia, escala 2 y un almacén para dos superficies. | El binding .NET aún no expone el almacén (la versión de ABI no sube: la cabecera es experimental). Decodificadores propios (hoy el registro usa stb_image). El núcleo dibuja las teselas por su camino bilineal general, lento en imágenes grandes. Windows. |
| T4.7 | Parcial | Primer paso, 15 dic: recortes redondeados anidados (uniformes, por esquina o elípticos, en cualquier orden y sin que uno tenga que estar dentro del otro) y bordes por lado bajo un recorte redondeado, en las dos rutas. Un recorte curvo dentro de otro guarda el anterior, con su cadena, en `CurvedClip::outer`; la copia vive en `FramePlan::curves`, un `std::deque` que no mueve sus elementos al crecer ni cuando la caché de planes o el plan anterior de T2.5 mueven el plan. `clip_contains`, `central` y `clip_central_pixels` recorren la cadena: un punto está dentro si lo está de cada curva y un pixel es central si lo es para todas, así que el oráculo cuenta en sus 256 muestras la intersección exacta y los tramos solo pintan seguido donde el pixel es central a todas las curvas. Cada curva cobra sus cajas de esquina (`clip_corner_samples`); la suma acota lo que se muestrea. El borde bajo recorte pasa al oráculo los pixeles que no son centrales al recorte, y allí cada muestra prueba el recorte; `quick_border_pixels` deja de contarlos como rápidos, así que se cobran como muestreados. `same_draw` (T2.5) y la huella de `resolved_shadow.h` comparan la cadena entera. Las capacidades `nested_rounded_clips` y `borders_in_rounded_clip` pasan a verdaderas en la tabla de la CPU. Pruebas: `aether.nested-rounded-clip` (nueva): 60 rellenos bajo dos o tres recortes y 60 bordes bajo ellos, con cobertura igual en cada pixel a la fracción de las muestras del núcleo que caen en todas las curvas, contada con un predicado escrito aparte (como mucho 2 pixeles distintos por caso por muestras sobre la curva), ningún pixel cambiado fuera de la intersección, cobertura a menos de 1/10 de la verdadera con 128 x 128 muestras, el cobro de esquinas por curva y el de pixeles de borde muestreados calculados aparte; 300 escenas variadas (rellenos, trazos, degradados, bordes sólidos y discontinuos, con y sin radios, translúcidos) con los mismos bytes y el mismo trabajo por tramos y por oráculo; al salir del recorte interior vuelve a valer solo el exterior. Ocho mutaciones a mano (probar solo la curva propia en cada una de las tres funciones o en el cobro, no guardar `outer`, no restringir la banda del borde, el borde por tramos o el oráculo del borde sin recorte): las ocho detectadas. `aether.native-surface-span-equivalence`: un caso dirigido nuevo (texto bajo dos recortes, bordes sólido y discontinuo bajo ellos) y el mínimo de escenas generadas en estricto sube de 47 a 48. `aether.b2-backend-capabilities` cambia los rechazos por pintados y comprueba que sin cada capacidad se rechaza. Guion de mutaciones de equivalencia: dos mutaciones nuevas (el tramo de borde ignora el recorte; la banda central solo mira el recorte propio), las dos detectadas; para la segunda el arco inferior derecho del recorte exterior del caso dirigido corta la banda central del interior. Detectores de memoria y de comportamiento indefinido: 82 pruebas del render sin avisos. Escena de banco `recortes_anidados` (vigesimoséptima medida). Pendiente: sombras bajo recorte redondeado (T4.3); recorte girado (T4.1); con cadenas largas el coste por muestra crece con la profundidad (se cobra por curva), y una máscara de recorte limitada a la caja lo dejaría constante. Segundo paso, 15 dic: sombras rectangulares (con o sin extensión y desenfoque) bajo un recorte redondeado, uniforme, por esquina o elíptico, solo o anidado. La cobertura de cada píxel que no es central al recorte se integra sobre una rejilla de 16 x 16 celdas: por cada subfila se calcula el intervalo de la recta dentro de la cadena de recortes (arcos cerrados por esquina) y se suman las integrales de la sombra por columna con sumas prefijas, así que la parte recortada no se muestrea en 256 puntos sino en 16 intervalos. Las integrales por columna y por fila se calculan solo cuando un píxel las pide y se guardan para el cuadro. Los píxeles centrales al recorte siguen por el camino de siempre. Coste nuevo: `shadow_clip_lines` (columnas y filas con integrales, 16 x 256 unidades) y `shadow_clip_pixels` (píxeles no centrales, 64 unidades; unos 100 ns medidos aparte por píxel, de 1 a 5 µs por línea). La capacidad `shadows_in_rounded_clip` pasa a verdadera en la tabla de la CPU; una sombra con radio bajo recorte redondeado se sigue rechazando con `nested_rounded_clip`. Pruebas: `aether.shadow-rounded-clip` (nueva): 160 escenas con semilla fija (53 anidadas, 113 con radios por esquina o elípticos); cada píxel de esquina igual, a un nivel, a una definición escrita aparte (integral cerrada de la gaussiana y pertenencia a elipse por celda), los demás píxeles idénticos a la misma escena con recortes rectangulares, tramos iguales al oráculo en bytes y trabajo, y el cobro igual a una cuenta independiente. Doce mutaciones a mano, las doce detectadas. `aether.native-surface-span-equivalence`: un caso dirigido nuevo (sombras bajo recortes elípticos y anidados) y una mutación nueva en el guion, detectada. Tercer paso, 15 dic: sombras con radio (uniforme, por esquina o elíptico, con o sin desenfoque) bajo un recorte redondeado, solo o anidado. Los píxeles centrales al recorte siguen por el camino de la sombra con radio y salen idénticos a la misma escena con recortes rectangulares. De los que no son centrales, con desenfoque, el que está entero dentro de la cadena de recortes (sus cuatro vértices dentro de cada curva, que es convexa) y no toca la caja B, o queda entero en ella, también va por el camino de siempre: la suma de sus subceldas sería la integral del píxel entero. Los demás (`needs_cells`, la misma función para el plan, el oráculo y los tramos) suman las subceldas de 16 x 16 del píxel recortado a la caja de dibujo cuyo centro está dentro de toda la cadena y fuera de B, con la maquinaria de tramos por subfila y cachés de fila y de columna que ya usaba el arco de B (`clipped_cover`, `arc(p, clip)`); sin desenfoque, contando las subceldas con centro además dentro de S. En esos píxeles el hueco de B se toma por centros de subcelda también cuando B es rectangular, el complemento exacto del relleno de la caja bajo el mismo recorte. Para no probar 272 centros por fila de subceldas, cada fila calcula con la raíz de la elipse el tramo de B, de S y de cada curva del recorte, con un margen que cubre el error de la raíz cerca de la tangente; solo los centros dentro del margen llaman al predicado exacto, así que el resultado es el mismo que probar cada centro. `shape` da caché a la columna de cada píxel que suma subceldas y `work` lo cuenta una vez con su arco recortado: las evaluaciones de Phi y Psi cobradas siguen siendo exactamente las hechas. Cobro del recorte: una sombra no muestrea el recorte en 256 centros por píxel, así que en vez de `clip_corner_samples` (768 por píxel de caja de esquina y curva) paga `shadow_clip_tests` (nuevo, 36: cuatro vértices por curva en el plan, en `work` y al pintar), y la de radio añade `clip_corner_samples` solo por cada píxel que suma subceldas y cada curva. Esto también baja el cobro de las sombras rectangulares bajo recorte (segundo paso), que integran tramos y no muestrean. Las cajas de esquina del cobro genérico por curva ahora se cortan con la caja de dibujo redondeada a píxeles enteros, y una esquina de radio 0 con vértice fraccionario en los dos ejes cuenta 1, porque sin eso el cobro no acotaba algunos píxeles; en las escenas del benchmark no cambia el trabajo de ninguna que ya existía (trigésima primera medida). La capacidad `shadows_in_rounded_clip` cubre ya las dos sombras. Pruebas: `aether.shadow-rounded-clip` suma 64 escenas con semilla fija (16 anidadas, 18 cajas elípticas, 9 sin desenfoque; 116.990 píxeles de esquina, 27.473 por subceldas): tramos iguales al oráculo en bytes, trabajo y cobros; evaluaciones cobradas iguales a las hechas (contador `RS_COUNT` en el binario de la prueba); `shadow_clip_tests`, `clip_corner_samples` y `corner_samples` mayores o iguales que los píxeles de esquina y de subceldas contados aparte; píxeles no de esquina idénticos al recorte rectangular; y uno de cada tres píxeles de esquina (39.003) igual, a un nivel, a una integral escrita aparte (forma cerrada en x de la gaussiana, Gauss-Legendre en y sobre los arcos, pertenencia por subcelda), con 2 píxeles a un nivel. Quince mutaciones a mano (el arco ignora el recorte; sin desenfoque se ignora el recorte o se cuentan las subceldas de B; centro de subcelda desplazado; columna sin caché; el píxel entero nunca pide subceldas o ignora B; la raíz del tramo de fila del lado equivocado; el tramo del recorte de otra fila; `work` sin los píxeles de subceldas o con el arco sin recorte; el oráculo sin sumar subceldas; el plan sin recorte en la forma; sin cobrar los vértices o las curvas de los píxeles de subceldas): las quince detectadas. Una columna sin caché, que antes escribía fuera de su memoria, ahora hace que el plan rechace la sombra. `aether.nested-rounded-clip` comprueba el cobro por curva con la nueva regla de píxeles enteros. `aether.native-surface-span-equivalence`: un caso dirigido nuevo (sombras con radio elípticas bajo un recorte elíptico y anidado) y una mutación nueva en el guion, detectada. `aether.b2-backend-capabilities`: las dos sombras bajo `PUSH_CLIP` con radio se pintan, y sin la capacidad se rechazan; la rectangular bajo recorte ya no cobra `clip_corner_samples`. `aether.frame-cost`: el tipo nuevo tiene cuentas. Límite medido: en 1080p la escena `sombras_radio_recorte_esquina` (tarjetas con radios elípticos bajo un recorte elíptico) supera el tope de 50 millones de unidades y se rechaza con motivo; el primer cuadro de la sombra con radio ya es caro sin recorte (`sombras_radio`, unos 33 ms en 1080p), y es lo siguiente que hay que bajar. `hole_of` se marca `always_inline` en GCC y Clang: al crecer `cover` el compilador dejó de integrarla y el primer cuadro de `sombras_radio` subía un 3,3 % en instrucciones; con la marca baja un 0,4 % frente al paso anterior. Pendiente en T4.7: recorte girado (T4.1). |
| T4.9 | Implementada | 22 dic, rama `render-nativo-filtro-fondo`. `APPLY_BACKDROP_FILTER` en la ruta general de la CPU: `blur`, `brightness`, `contrast` y `saturate`, en cadena, del fondo ya pintado, recortados a la forma (radios uniformes, por esquina o elípticos) y a sus recortes. La cuenta (`rendering/filters/backdrop_plan.h`, `software/backdrop_filter.h`) reduce la imagen por mitades antes de la gaussiana, así que el coste por píxel no crece con el radio, y va por filas, sin copiar la superficie. Dentro del grupo de opacidad del propio elemento, el fondo es lo que hay debajo del grupo; en el de un antepasado, solo lo pintado dentro. El daño parcial y el scroll por composición se amplían a la zona de lectura de cada filtro, y su resultado se guarda entre cuadros (64 MiB) mientras lo de debajo no cambie. Pruebas: `aether.b2-backdrop-filter` (gaussiana en doble precisión, 32 casos, máximo 1,5/255; 60.000 secuencias al azar con la verificación encendida, sin diferencias; mutaciones detectadas) y `aether.native-surface-backdrop-general` (desde HTML). De paso se arregló una capa guardada que el scroll llevaba bajo el borde fraccionario de su contenedor sin volver a recortarla. El módulo .NET de GPU escribe el filtro en vez de omitirlo. | Dentro de un giro, un sesgo o una escala distinta por eje se rechaza (`backdrop_filter`; el módulo .NET lo omite). El parser del motor solo admite `blur()`. `blur(r)` usa sigma = r/2, como Direct2D y Cairo aquí; los navegadores usan sigma = r. |
| T6.11 | Implementada | 22 dic, rama `render-nativo-filtro-fondo`. Capas con opacidad (T6.3) y filtro de fondo en Direct3D 11 con las cuentas de T4.9 (`gpu/shaders/backdrop.hlsli`, `gpu/backdrop_passes.h`): copia de la zona leída, reducción por mitades, gaussiana en dos pasadas sobre texturas de trabajo RGBA16 que se reutilizan, y la figura sustituye el destino según su cobertura (mezcla con dos salidas). Los shaders anteriores no cambian. `aether.gpu-encoder`: 412 escenas a 2/255 de la CPU como mucho; bajo Wine, igual, y a 1/255 de la emulación. | Medir en la GTX 1650 SUPER (`gpu-d3d11/filtro-fondo/LEEME.md`). Dos desenfoques con un color en medio los pinta la CPU. Unir con el repintado parcial de T6.17. |
| T7.1 | Implementada, apagada por defecto | Modelador OpenType propio, solo de cabeceras, en `native/src/rendering/text/shaping` (sin ninguna biblioteca de modelado): normalización Unicode, plan de rasgos como el modelador por defecto de HarfBuzz 15 (que solo se usa como oráculo para generar el corpus, fuera del repositorio), GDEF, GSUB 1-6 y 8, GPOS 1-9, tabla `kern` formato 0, sentido propio de la escritura, espacios de reserva y colocación de marcas sin GPOS por clase combinante. En la ruta general, `aether_text_host_set_shaping` (ABI 0.53, cabecera experimental del host; apagado por defecto, así que medir y pintar dan lo mismo que antes) pasa el texto por el modelador: cara por grupo de letra y marcas, segmentos por cara y escritura, desplazamientos de marcas al pintar; tabla Script generada de la UCD 15.1. Prueba `aether.text-shaping`: corpus `native/tests/fixtures/shaping/corpus.txt` (`native/scripts/gen_shaping_corpus.py`, 6.721 comprobaciones en 8 fuentes) igual a la referencia en glifo, grupo, avance y desplazamiento; en local, unos 65.000 casos más con fuentes del sistema (FreeFont, Liberation, DejaVu Mono), 0 diferencias. `aether.text-typography` lo prueba en el host. Objetivo de fuzzing `aether_fuzz_text_shaping`. Limpio con ASan y UBSan. Con el modelado activo, `shape()` guarda cada línea modelada por texto, familias, cara, tamaño y estilo (hasta 16.384, se vacía al cambiar la generación): en un banco aparte con 20 palabras de inglés, español y portugués en DejaVu a 16 px, modelar costaba unos 2 µs por palabra frente a 0,08 sin modelado, y con la caché unos 0,06 µs por palabra repetida. | Encenderlo por defecto, y que el binding .NET lo exponga (hoy no lo enlaza). Sin escena en el benchmark del render (apagado no cambia nada); la caché no se desaloja por uso, solo por tope. Tabla `kern` en formatos distintos de 0, cajas de marcas en fuentes CFF, espaciado entre letras con ligaduras. Windows. |
| T7.2 | Implementada | UAX #9 completo en `native/src/rendering/text/bidi/unicode_bidi.h` (Unicode 15.1, P1-P3, X1-X10, W1-W7, N0-N2, I1-I2, L1-L2, ayuda para L4), tablas de `native/scripts/gen_bidi_tables.py`. Con los ficheros oficiales, BidiTest 770.241/770.241 y BidiCharacterTest 91.707/91.707; prueba `aether.text-bidi` con un subconjunto fijo. En el host con modelado, cada línea se resuelve con la dirección base de `aether_text_host_set_base_direction` (ABI 0.53: `AETHER_TEXT_DIRECTION_LTR`, por defecto, `RTL` o `AUTO`, la del primer carácter fuerte de la línea), los tramos se cortan también por nivel, se modelan en su dirección con reflejo de paréntesis y se colocan en orden visual. Limpio con ASan y UBSan. | Hoy solo ordena dentro de cada comando de texto: el motor emite un comando por palabra y coloca las palabras él mismo en orden lógico, así que una frase con palabras hebreas o árabes entre latinas sale con las palabras en orden lógico. Reordenar las palabras de la línea, `direction` y `unicode-bidi` por elemento, la alineación de inicio y fin y el corte bidireccional son del layout del motor. La dirección es del anfitrión entero, no de cada elemento. Windows. |
| T7.3 | Parcial | Modeladores árabe (también siríaco y su signo de abreviatura, `stch`), hebreo y tailandés/lao, elegidos como en la referencia por la escritura del texto y la que ofrece la fuente: máquina de unión con la tabla ArabicShaping de la UCD, máscaras isol, fina, fin2, fin3, medi, med2 e init y pausas del plan, reorden de marcas modificadoras árabes, GPOS cursivo (tipo 3), reorden de marcas y formas de presentación hebreas con el GPOS desactivado si la fuente no trae `hebr`, descomposición de SARA AM. Fuente sintética `aethercomplex-400.ttf` (CC0, `make_complex_fonts.py`, reproducible) para curs, mark, mkmk, rlig y las formas siríacas. El corpus de T7.1 incluye estas escrituras; en local, 0 diferencias con FreeFont y DejaVu en árabe, siríaco, hebreo y tailandés. Fuzzing con textos de las nuevas escrituras. Limpio con ASan y UBSan. | No prioritario por decisión tuya del 19 dic (prioridad: inglés, español y quizá portugués): índicas, USE, jemer, birmano y hangul, reserva árabe con formas de presentación para fuentes sin rasgos, reserva tailandesa en uso privado y selectores de variación mongoles. La unión árabe no cruza un corte de tramo (cambio de cara o de estilo). Datos Unicode en 15.1 (la referencia usa la 18). Windows. |
| T7.7 | Parcial: COLR v0 | Capas de color planas: `native/src/rendering/text/font_color.h` lee COLR (versiones 0 y 1, solo los registros de la 0) y la paleta 0 de CPAL; el validador de contornos ya no rechaza las fuentes con COLR y CPAL (Segoe UI Emoji las trae). En la ruta general cada glifo con capas se pinta como un tramo por capa, cada uno con el color de la paleta, y la capa 0xFFFF con el color del texto; la línea en caché guarda esos colores. La GPU recibe los mismos comandos de texto, así que no hace falta un atlas de color. Reserva de símbolos y emoji en el host (UTS #51, tablas Emoji 15.1 de `native/scripts/gen_emoji_tables.py`): un carácter con presentación de emoji, o con U+FE0F, prefiere una cara con capas de color (también frente a una primaria que lo tenga en monocromo); con U+FE0E, una sin color. Las secuencias con ZWJ, los tonos de piel, las etiquetas, U+20E3 y los pares de indicadores regionales van en un grupo de una sola cara y pasan por GSUB aunque el modelado esté apagado. Módulo .NET: `WindowsNativeGpuRenderOptions.FallbackFamilies` (por defecto Segoe UI Symbol y Segoe UI Emoji, registradas desde `seguisym.ttf` y `seguiemj.ttf`) y `NativeTextHost.SetFallbackFamilies` (enlaza la función 0.51, sin cambiar la ABI). Fuentes sintéticas `aethercolor-400.ttf` y `aethersymbol-400.ttf` (CC0, `make_color_fonts.py`, reproducibles). Pruebas: `aether.text-typography` (elección de cara, secuencias, capas) y `aether.text-emoji` (píxeles de cada capa, color del texto, secuencias y banderas, ancho medido igual al pintado; rápido igual a referencia, caché igual, GPU emulada a 1/255). | COLR versión 1 (degradados y transformaciones; si Segoe UI Emoji solo trae la 1, sale el contorno monocromo del glifo base). La sombra de texto pinta cada capa en el color de la sombra. Mapas de bits (CBDT, sbix) y SVG siguen rechazados. Fuentes de más de 16 MB se rechazan (comprobar el tamaño de `seguiemj.ttf`). Windows y .NET sin compilar ni probar aquí. |

Sobre la CI (T0.8), comprobado el 13 de diciembre de 2026: `.github/workflows/ci.yml` ya se dispara con cada push a cualquier rama y con cada PR, y ya tiene un trabajo de Windows que compila el núcleo con MSVC y ejecuta `ctest`, además de Linux y macOS. Lo que falta no es un trabajo nuevo, sino que GitHub Actions se ejecute: la última ejecución visible del repositorio es del 11 de noviembre de 2026, `main` tiene 142 commits posteriores sin ninguna, y la rama `render-nativo` y su PR tampoco tienen. No puedo ver desde aquí por qué no se ejecuta ni cambiarlo. Mientras siga así, ninguna tarea puede pasar a "completada".

Rutas rápidas que la prueba de T0.6 no puede vigilar desde la ABI pública:

1. El radio propio de un degradado. El motor emite los degradados con radio 0 dentro de un recorte redondeado, así que esa rama del núcleo no se ejecuta desde la lista pública. El recorte redondeado sí está cubierto. Tampoco se alcanza desde la ruta HTML directa, que rechaza un degradado con `border-radius` (caso B8 de `tests/test_b0_gradient.cpp`). Hasta que un productor la emita es código sin uso; vigilarla exige construir a mano un cuadro preparado, lo que encaja en T1.1.
2. La caja de las capas de opacidad. La lista pública no lleva grupos de opacidad (el motor reparte la opacidad por comando), así que la ruta de capas solo se alcanza desde la ruta HTML directa, que no tiene modo de referencia.

Además, una mutación es equivalente y no cuenta: el recorte del hueco redondeado de un trazo es redundante porque el hueco es concéntrico con el contorno.

Límites del núcleo encontrados al escribir la prueba. No son errores de los tramos; el modo estricto los rechaza con su motivo, pero dependen de la escala de dispositivo y hay que resolverlos en las tareas indicadas:

- Bordes por lado: el presupuesto cobra 1.024 unidades por píxel de borde. Con el tope de 50.000.000, un cuadro admite unos 48.800 píxeles de borde por lado; una escena que se pinta a escala 1,5 se rechaza a escala 2 con motivo `LIMIT`. (T1.3, T2.8, T4.13)
- Sombra de caja: un desenfoque mayor de 64 píxeles de dispositivo, o entre 0 y 1, se rechaza con `BOX_SHADOW_RANGE`. Un desenfoque CSS de 40 px se pinta a escala 1 y se rechaza a escala 2. (T4.3, T4.13)
- Opacidad de grupo: al no existir en la lista pública, un elemento con `opacity` y varios hijos superpuestos no se compone como grupo. Es una decisión de la display list, no del render. (T1.9, T2.4, decisión 2 de la sección 8)
- Resuelto el 15 dic con el tope que crece con el objetivo (T1.3, segundo paso): `panel` se pinta en 4K. Lo que sigue es el historial. Presupuesto por cuadro en 4K: la escena `panel` del benchmark (radios, trazos, bordes por lado, degradados y texto) cobra 21 millones de unidades en 1080p y se rechaza con `LIMIT` en 4K al superar el tope de 50 millones. Un panel corriente en 4K tiene que pintarse. (T1.3, T2.8, T4.13) Desglose medido con el coste neutral (T1.3), en 1080p: bordes de los bordes por lado 6,7 millones, rellenos 3,4, muestras de esquina 3,2, objetivo 2,1, trazos redondeados 1,8, borde de degradados 1,2, el resto menos de 1. En 4K todo se multiplica por 4 (unos 84 millones) y el rechazo llega en los rellenos con 46,8 millones ya cobrados.
- Escala de pantalla en `main`: la ruta general de `main` (2f920fb) ignora la escala y pinta solo un cuarto de un cuadro 4K; la rama la aplica. Las medidas de `main` en 4K no son comparables.

El informe de `aether_surface_render_with_text` incluye ahora `raster_work`, las unidades cobradas al presupuesto del rasterizador, para que las pruebas y los benchmarks puedan compararlas.
