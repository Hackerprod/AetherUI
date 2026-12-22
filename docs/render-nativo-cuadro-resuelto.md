# Cuadro resuelto del render propio (T1.1)

Estado: **propuesta, versión 1 del formato, pendiente de aprobación.** Los tipos, la validación y el volcado están en `native/src/rendering/resolved/resolved_frame.h` y su prueba en `native/tests/test_resolved_frame.cpp`. El resolvedor está en `native/src/rendering/resolved/resolve.h` y se ha comprobado en modo sombra (sección 12). El núcleo todavía no pinta a partir de este cuadro: eso es el resto de T1.2.

## 1. Qué es y para qué

Hoy `render_impl` (`native/src/rendering/software/render_kernel.h`) hace dos trabajos en la misma función: en una primera pasada interpreta los comandos, resuelve geometría, recortes y capas y cobra el presupuesto de CPU; en una segunda pasada pinta. Lo que une las dos pasadas es `DrawData`, una estructura privada que mezcla datos del dibujo con datos que solo le sirven a la CPU (máscaras de glifos ya rasterizadas, punteros a píxeles de imagen, sigma en píxeles, índices de evento).

El cuadro resuelto es esa frontera hecha pública y limpia: lo que hay que pintar, ya decidido, sin nada que dependa de quién lo pinta. El resolvedor lo produce una vez por cuadro; el rasterizador de CPU, el backend de Direct3D 11 y un futuro backend de Vulkan lo consumen sin volver a leer la display list.

## 2. Reglas del formato

1. **Ningún campo dice quién va a pintar.** No hay costes de CPU, punteros a píxeles, formatos de textura ni identificadores de un API gráfico. Lo que un backend no sepa pintar lo rechaza él con su motivo (T1.3), no el formato.
2. **Recursos por identidad.** Las imágenes y las fuentes se nombran con un identificador de 128 bits derivado de su contenido. Cada backend guarda su propia copia (píxeles en memoria, textura, atlas) en el gestor de recursos de T1.6.
3. **Tablas planas con índices.** Una cabecera común de 24 bytes por operación y una tabla por tipo de carga. No hay memoria propia por operación, y cada tabla ya tiene la forma de un flujo de instancias.
4. **Todo tipado y validable.** `validate()` comprueba la estructura completa antes de que un backend la toque.
5. **Versión propia.** `format_version` sube cuando cambia el significado o la forma de un campo. No es parte de la ABI pública.

## 3. Modelo de coordenadas

- El cuadro mide `width` × `height` píxeles de dispositivo.
- Cada operación nombra un **nodo de transformación**. Su geometría está en el espacio local de ese nodo y la matriz `device` del nodo la lleva a píxeles de dispositivo. La escala del dispositivo vive en el nodo raíz, así que no hay un segundo sitio donde aplicarla.
- La convención de matriz es la de `aether_transform_matrix`: `x' = x*m11 + y*m21 + dx`, `y' = x*m12 + y*m22 + dy`.
- Cada nodo guarda `local` (hacia su padre) y `device` (acumulada). `device` es la que manda al pintar; `validate()` comprueba que coincide con `local` compuesta con la del padre. Guardar las dos permite que el compositor mueva un scroll recalculando solo las acumuladas, sin volver a resolver (T1.9).
- La geometría va en `double`. El núcleo actual calcula en `double` y la separación de T1.2 tiene que dar los mismos bytes; un backend de GPU convierte a `float` al llenar sus instancias.
- Un rectángulo local (`Rect`) es origen y tamaño: `x`, `y`, `width`, `height`, tal como lo entrega el productor. Guardar el borde derecho en lugar del ancho pierde decimales cuando el ancho es mucho menor que la posición, y el lector de la CPU necesita recuperar exactamente el número de entrada. Las cajas en píxeles de dispositivo (`Box`, en `device_bounds`) sí van por sus bordes.
- Los colores llegan sin premultiplicar, en [0,1], tal como salen de la display list. El formato no convierte espacios de color.

## 4. Tablas

| Tabla | Contenido |
| --- | --- |
| `transforms` | Árbol de transformaciones. El nodo 0 es la raíz. Un nodo puede estar ligado a un scroll. Cada nodo recuerda el comando de entrada que lo abrió (`source`). |
| `scrolls` | Identificador del scroll y su desplazamiento actual. |
| `clips` | Cadena de recortes. Cada nodo tiene su forma (rectángulo, radios elípticos por esquina, transformación), un rectángulo conservador en píxeles de dispositivo de toda la cadena y el comando de entrada que lo abrió (`source`). |
| `gradients`, `stops` | Degradados lineales con su caja, dirección y paradas. |
| `images`, `fonts` | Recursos que usa el cuadro, por identidad. |
| `glyphs` | Identificador de glifo y posición relativa al origen de su tirada. |
| `filter_steps` | Pasos de filtro (desenfoque, brillo, contraste, saturación). |
| `chunks` | Rangos de operaciones con el identificador de trozo de pintado del motor. Pueden anidarse. |
| `operations` | La lista ordenada de pintado: tipo, papel, transformación, recorte, opacidad, índice de su carga e índice del comando de entrada que la produjo, para que un backend pueda decir qué comando rechaza. |

El recorte resuelto que pide el roadmap ("rectángulo más pila de formas") es `ClipNode`: `device_bounds` es el rectángulo, y la cadena de padres con `rect`, `radii` y `transform` es la pila de formas. Un backend usa el rectángulo como tijera y decide cómo cubrir las formas: la CPU con cobertura por span, la GPU con distancia con signo o plantilla.

## 5. Operaciones

| Operación | Carga | Notas |
| --- | --- | --- |
| `fill` | `Fill` | Rectángulo con radios por esquina y pintura sólida o degradada. |
| `stroke` | `Stroke` | Trazo centrado en el borde del rectángulo. |
| `borders` | `Borders` | Los cuatro lados de una caja juntos (arriba, derecha, abajo, izquierda), con estilo y color por lado. |
| `box_shadow` | `BoxShadow` | Semántica de CSS: desplazamiento, radio de desenfoque, extensión, color, interior o exterior. |
| `image` | `ImageDraw` | Rectángulo de origen en píxeles de la imagen y de destino en el espacio local. |
| `glyphs` | `GlyphRun` | Fuente, tamaño, origen de la línea base, rango de glifos, pintura y radio de desenfoque. |
| `backdrop_filter` | `BackdropFilter` | Zona redondeada y lista de pasos de filtro sobre lo ya pintado. |
| `begin_layer` / `end_layer` | `Layer` / ninguna | Lo pintado entre las dos se compone como una unidad con la opacidad de `begin_layer`. |

La opacidad está en la cabecera común porque todas las operaciones la admiten. El papel (`Role`) distingue el contenido de las piezas de una barra de desplazamiento, para que el compositor pueda tratarlas aparte.

## 6. Traducción de las 19 etiquetas de la display list

| Etiqueta pública (`aether.h`) | En el cuadro resuelto |
| --- | --- |
| `FILL_ROUNDED_RECT` | `fill` con pintura sólida. |
| `DRAW_BOX_SHADOW` | `box_shadow`. |
| `FILL_ROUNDED_RECT_GRADIENT` | `fill` con pintura degradada; las paradas van a `stops`. |
| `STROKE_ROUNDED_RECT` | `stroke`. |
| `DRAW_TEXT` | `glyphs` con pintura sólida. El resolvedor conforma el texto una sola vez. |
| `DRAW_TEXT_GRADIENT` | Hoy, `image`: la ruta general compone el degradado con las máscaras de los glifos en baldosas BGRA8 alineadas a píxel (`general/text_effects.h`, T4.5) antes de resolver. El formato conserva `glyphs` con pintura degradada para un backend que lo pinte directamente. |
| `PUSH_CLIP` / `POP_CLIP` | Un nodo nuevo en `clips`, hijo del recorte vigente. Las operaciones de dentro lo nombran; no quedan operaciones de apilar y desapilar. |
| `FILL_BORDER_SIDE` | Los lados consecutivos de una misma caja se agrupan en un `borders`. |
| `DRAW_TEXT_SHADOW` | `glyphs` con el origen desplazado, color de la sombra y radio de desenfoque. Comparte los glifos de su texto. Con desenfoque, la ruta general entrega la sombra ya desenfocada como `glyphs` de una fuente fabricada con sus baldosas A8, con radio 0 (`general/text_effects.h`, T4.8). |
| `DRAW_BACKGROUND_IMAGE` | `image`; la imagen entra en `images` por identidad. |
| `APPLY_BACKDROP_FILTER` | `backdrop_filter`; la lista del motor va a `filter_steps`. |
| `PUSH_TRANSFORM` / `POP_TRANSFORM` | Un nodo nuevo en `transforms`, hijo del vigente. |
| `PUSH_SCROLL_OFFSET` / `POP_SCROLL_OFFSET` | Un nodo de transformación ligado a una fila de `scrolls`. |
| `DRAW_SCROLLBAR_CHROME` | Varios `fill` con papel de pista, pulgar o esquina. El comando público solo trae geometría; el color lo fija hoy la preparación (gris al 55 % en los pulgares y al 28 % en la esquina, `prepare_kernel.h`) y seguirá fijándose en un único sitio para todos los backends. |
| `BEGIN_PAINT_CHUNK` / `END_PAINT_CHUNK` | Una fila en `chunks` con el rango de operaciones. |

Las 19 etiquetas tienen traducción y ninguna necesita un campo de un backend. Además, los grupos de opacidad de la ruta HTML directa (`BeginOpacity` y `EndOpacity` del modelo de preparación) se traducen a `begin_layer` y `end_layer`.

El formato expresa cosas que el rasterizador de CPU todavía rechaza con motivo (rotaciones, radios distintos por esquina, sombras interiores, imágenes, filtros). Eso es intencionado: que el formato las exprese no las da por hechas, y cada backend sigue rechazando lo que no pinta bien.

## 7. Validación

`validate(frame)` devuelve el primer defecto con su código, la tabla y la fila, o nada si el cuadro es coherente. Comprueba versión, dimensiones, límites, números finitos y en rango, índices, orden de padres, coherencia de las matrices acumuladas, que un nodo de scroll sea una traslación, rectángulos no invertidos, radios no negativos, colores y opacidades en [0,1], paradas ordenadas, rangos de glifos y de pasos de filtro, origen de imagen dentro de la imagen, que cada operación tenga la carga de su tipo, capas equilibradas y trozos bien anidados.

La prueba construye un cuadro con la traducción de las 19 etiquetas, comprueba que valida y aplica 62 defectos distintos; cada uno debe detectarse con su código.

## 8. Volcado de depuración

`dump(frame)` escribe un texto con una fila por línea. Cada número sale con la forma decimal más corta que lo recupera exacto (`std::to_chars`), así que dos cuadros dan el mismo texto si y solo si son iguales campo a campo, con cualquier compilador conforme. `fingerprint(frame)` es el FNV-1a de 64 bits de ese texto.

La prueba compara el volcado del cuadro de muestra con `native/tests/golden/resolved-frame-v1.txt` byte a byte y comprueba que cambiar un campo en su último bit cambia el texto. En T1.2 este volcado sirve para comparar el cuadro resuelto de una misma escena entre commits.

## 9. Tamaño

Medido con GCC 13 en Linux de 64 bits:

| Pieza | Bytes |
| --- | --- |
| Cabecera de operación | 24 |
| `Fill` | 120 |
| `Stroke` | 128 |
| `Borders` | 272 |
| `BoxShadow` | 152 |
| `ImageDraw` | 72 |
| `GlyphRun` | 80, más 24 por glifo |
| `BackdropFilter` | 104 |
| `Layer` | 40 |
| Nodo de transformación | 112 |
| Nodo de recorte | 144 |

Una caja con relleno cuesta 144 bytes y una tirada de 10 glifos 344. El cuadro de muestra de la prueba (14 operaciones de todos los tipos, con sus tablas) ocupa 2.796 bytes. La medida sobre escenas reales está en la sección 12.

## 10. Revisión contra el backend de GPU

- **T6.4 (rectángulos y bordes con distancia con signo):** `Fill`, `Stroke` y `Borders` ya llevan radios elípticos por esquina y los rectángulos exterior e interior, que es lo que evalúa el sombreador. Los lados de un borde van juntos, que es lo que necesita la selección por diagonal.
- **T6.12 (lotes e instancias):** cada tabla de cargas es un arreglo homogéneo. Un backend agrupa operaciones consecutivas del mismo tipo y la misma textura recorriendo `operations` en orden, sin reinterpretar nada.
- **Recorte:** `device_bounds` sirve de tijera en cualquier backend, y la forma se resuelve aparte.
- **Texto:** la tirada lleva identificadores de glifo y posiciones, no máscaras. La CPU pide las máscaras a la caché de glifos y la GPU usa su atlas (T3.1, T1.6).

## 11. Puntos abiertos

1. **Texto en T1.2.** El núcleo recibe hoy máscaras ya rasterizadas por tirada. En el primer paso de T1.2 el resolvedor llenará `glyphs` y, de forma transitoria, una tabla lateral llevará cada tirada a su máscara actual. Esa tabla desaparece cuando exista la caché de glifos.
2. **Muestreo de imágenes.** La versión 1 no lleva modo de muestreo. Se añade cuando el motor exponga `image-rendering`, con cambio de versión.
3. **Espacio de color.** No se convierte. Si más adelante se mezcla en lineal, será un campo del cuadro, no una decisión de cada backend.
4. **Modos de mezcla y filtros de capa.** `Layer` solo lleva opacidad. La display list pública no tiene hoy etiquetas de grupo; cuando las tenga se amplía `Layer`.
5. **Trazos con guiones y degradados radiales o cónicos.** No existen en la display list actual, así que no están en la versión 1.

## 12. Resolvedor y comprobación sobre cuadros reales (T1.2, paso 1)

`native/src/rendering/resolved/resolve.h` traduce un `PreparedFrame` al cuadro resuelto. Lee el cuadro preparado común (`preparation::PreparedFrame`), que es el que usan la lista general y la ruta HTML directa de producción (`aether_interaction.cpp`). No lee el cuadro propio de la ruta HTML directa (`InteractionPreparedFrame`), que hoy solo usan dos pruebas; su destino depende de T1.8. No cobra trabajo ni rechaza por lo que un rasterizador sepa pintar: solo falla por texto sin conformar, datos incoherentes o límites del formato.

Su prueba propia, `aether.resolve` (`native/tests/test_resolve.cpp`), corre en la compilación normal: prepara a mano un cuadro de 22 comandos con todos los tipos del modelo de preparación, lo resuelve y comprueba campo a campo las 12 operaciones, los nodos de transformación y scroll, los recortes en píxeles, la imagen compartida, las posiciones de los glifos y el volcado contra `native/tests/golden/resolve-v1.txt`. También comprueba que un texto sin conformar falla con su motivo y su evento en vez de omitirse.

El núcleo, por defecto, todavía no consume el cuadro resuelto (el lector que lo hace está más abajo, en el paso 3, detrás de una opción). Para probar el formato contra cuadros reales hay un modo sombra, apagado por defecto: con la opción de CMake `AETHER_RESOLVED_SHADOW=ON`, cada cuadro que pasa por la entrada única del núcleo (`render_impl`, `native/src/rendering/software/resolved_shadow.h`) se resuelve y se valida además de pintarse, sin cambiar lo que se pinta. Si el núcleo acepta un cuadro que el resolvedor no sabe expresar o que no valida, el proceso aborta con el motivo.

Corrección del 13 de diciembre: la primera versión del modo sombra enganchaba solo las tres entradas de `software_renderer.cpp` y dejaba fuera los cuadros de la ruta HTML directa, que llama al núcleo sin pasar por ellas. Las cifras de entonces (1.748 cuadros, 1.720 aceptados) cubrían solo la lista general. Las de abajo cubren todas las rutas.

Resultado en Linux (GCC 13, Release), con las 47 pruebas del render propio y las 4 de interacción en modo sombra (51 pruebas, todas pasan):

| Medida | Valor |
| --- | --- |
| Cuadros del tipo común que entraron al núcleo | 2.039 |
| De ellos, aceptados por el núcleo | 1.836 |
| Aceptados que no se resolvieron o no validaron | 0 |
| Cuadros que el resolvedor no tradujo (también rechazados por el rasterizador) | 3 |
| Cuadros del tipo propio de la ruta HTML directa, que el resolvedor no lee | 48 |
| Operaciones resueltas | 42.759 |
| Bytes por operación, contando todas las tablas | 196 de media |

Tras el paso 3 (una operación por cada evento de dibujo, nodos con `source`), con 53 pruebas (las 51 de arriba y las dos de coste de degradado y de sombra): 2.364 cuadros, 1.850 aceptados, 0 aceptados sin resolver o sin validar, 3 sin traducir, 48 sin lector, 42.781 operaciones y 196,9 bytes por operación.

Por escena del benchmark, a 1080p (medido antes del paso 3; cada nodo ocupa ahora 8 bytes más):

| Escena | Operaciones | Glifos | Bytes del cuadro | Bytes por operación |
| --- | --- | --- | --- | --- |
| `planos` | 21 | 0 | 3.648 | 174 |
| `sombras` | 29 | 0 | 5.056 | 174 |
| `interfaz` | 109 | 411 | 23.184 | 213 |
| `panel` | 116 | 411 | 24.856 | 214 |
| `texto` | 905 | 3.919 | 190.000 | 210 |

Coste medido de resolver y validar en modo sombra: unos 0,26 ms por cuadro en `texto` (5,4 ms frente a 5,7 ms de P50 en dos pasadas alternas) y dentro del ruido en `panel` y `planos`. Es un coste añadido solo en modo sombra; cuando el núcleo consuma el cuadro resuelto, sustituirá trabajo que hoy hace la primera pasada.

Lo que el resolvedor no puede producir todavía, porque la captura actual lo rechaza o lo transforma antes de la preparación: `backdrop_filter` y el papel de las piezas de la barra de desplazamiento (la preparación las entrega ya como rellenos). Llegan con la captura única de T1.4.

Lo que el paso siguiente de T1.2 tiene que respetar para no cambiar ni un byte, visto al leer `render_impl`:

1. El rasterizador devuelve el índice del comando y el trabajo acumulado cuando rechaza, y la ruta general los usa para su informe. Por eso cada operación lleva `source`, y el plan de la CPU debe recorrer las operaciones en orden y cobrar en el mismo punto.
2. El núcleo suma por separado las traslaciones de transformación y las de scroll. El plan debe rehacer esa suma con las matrices `local` de la cadena, no con la acumulada, para obtener los mismos decimales.
3. El núcleo rechaza una transformación que no es traslación en el momento de apilarla, aunque no se pinte nada debajo. En el cuadro resuelto ese nodo existe sin operaciones; el plan debe revisar los nodos para conservar el rechazo.
4. Un trazo sin grosor con radios distintos por esquina hoy se rechaza; el resolvedor lo omitía (desde el paso 3 lo conserva como operación). Una sombra de texto con extensión o interior hoy se rechaza como no soportada; el resolvedor la da por incoherente. Son casos límite que el plan debe seguir rechazando igual.
5. Las máscaras de glifos se buscan hoy por fuente, glifo, banderas y fase de subpíxel. Hasta que exista la caché de glifos, una tabla lateral llevará cada tirada a sus máscaras.

### Lector del cuadro resuelto en la CPU (T1.2, paso 3)

Con la opción de CMake `AETHER_RESOLVED_PLAN=ON` (apagada por defecto), la primera pasada del núcleo deja de recorrer los eventos del cuadro preparado. El cuadro se resuelve y un lector (`native/src/rendering/software/resolved_plan.h`) recorre el cuadro resuelto en el orden original y entrega a la pasada de admisión lo que lee de sus tablas: geometría, pinturas, recortes, transformaciones, scroll, capas e imágenes. La pasada de admisión es la misma función (`plan_events`), que ahora acepta cualquier secuencia de eventos; `plan_frame` es esa función sobre los eventos del cuadro preparado.

Cambios en el formato que hizo falta para que el lector recupere exactamente lo que entró:

- `Rect` es origen y tamaño (sección 3). Con bordes se perdían decimales del ancho.
- Los nodos de transformación y de recorte llevan `source`, igual que las operaciones. El lector mezcla nodos y operaciones por `source` y así repite los rechazos en el mismo comando, incluido el de una transformación que no es traslación sin nada pintado debajo (punto 3 de la lista anterior).
- Cada evento de dibujo tiene su operación: un trazo sin grosor, una tirada sin glifos o un degradado de una sola parada ya no se omiten ni se convierten. `validate()` los admite.
- Un lado de borde declarado con estilo `none` o `hidden` no tiene expresión en el formato (`none` queda para el lado ausente): el resolvedor falla y decide la vía de eventos, que lo rechaza como antes.
- `resolve()` entrega aparte los enlaces de recursos (`Bindings`): el contenido de cada imagen del cuadro.

Límites de este paso, que es un puente y no el final:

- La pasada de admisión sigue trabajando con los tipos de comando de la preparación; el lector los rehace desde las tablas. La conversión `float` a `double` a `float` es exacta. Quitar esos tipos de la lista de dibujo queda para el paso 4.
- El texto no sale todavía de las tablas: cada tirada de glifos se enlaza por `source` con el texto preparado, que lleva la tirada conformada y la clave de sus máscaras (punto 5). Depende de la caché de glifos (T1.6).
- Si el cuadro no se resuelve o el lector no lo puede leer, decide la vía de eventos. El cuadro propio de la ruta HTML directa sigue siempre por la vía de eventos.
- La memoria de las tablas no pasa por la contabilidad del almacén de la ruta HTML directa.

Comprobación en Linux (GCC 13, Release). El modo sombra anota una huella del plan de cada cuadro: estado, índice, trabajo, cuentas y la lista de dibujo completa con el contenido de sus degradados, bordes, imágenes y máscaras. Se pasaron las mismas 53 pruebas con el plan hecho desde los eventos y con el plan hecho desde el cuadro resuelto:

| Medida | Valor |
| --- | --- |
| Procesos de prueba comparados | 43, con la misma huella en los dos modos |
| Planes | 1.926, de ellos 1.877 aceptados y 49 rechazados |
| Planes hechos desde el cuadro resuelto | 1.923 (los otros 3 no se resuelven y van por eventos) |
| Comandos rehechos comparados con el evento original | 46.343, todos iguales en valores, orden y scroll |
| Pruebas con el lector activo | 53 de 53, incluidas las imágenes de referencia y la comparación byte a byte con el rasterizador de referencia |

Los 46 rechazos que pasan por el lector dan el mismo estado, el mismo índice de comando y el mismo trabajo que por eventos.

Rendimiento a 1080p, mejor P50 de seis pasadas de 60 cuadros, plan desde eventos frente a plan desde el cuadro resuelto:

| Escena | Eventos (ms) | Cuadro resuelto (ms) | Diferencia |
| --- | --- | --- | --- |
| `planos` | 1,419 | 1,439 | +1,4 % |
| `sombras` | 9,774 | 9,782 | +0,1 % |
| `interfaz` | 2,199 | 2,143 | -2,5 % |
| `panel` | 8,017 | 7,807 | -2,6 % |
| `texto` | 5,205 | 5,538 | +6,4 % |

Las diferencias negativas son ruido de esta máquina compartida: el lector solo añade trabajo. Para separar el coste del ruido se contaron las instrucciones por cuadro con `native/scripts/bench_instructions.py` (sección «Instrucciones por cuadro» de `native/bench/README.md`), una medida que en esta máquina repite exacta:

| Escena | Diferencia en instrucciones por cuadro |
| --- | --- |
| `planos` | +0,08 % |
| `sombras` | +0,02 % |
| `interfaz` | +0,73 % |
| `panel` | +0,21 % |
| `texto` | +2,86 % (1,46 millones por cuadro) |

En `texto` el lector copia cada glifo a las tablas y rehace los comandos en cada cuadro. Se probó conservar la memoria del lector entre cuadros: ahorraba 0,15 puntos en instrucciones y añadía estado por hilo, así que se descartó. Lo que de verdad lo baja es no rehacer las tablas de glifos en cada cuadro (T1.6 y T1.7).

Por eso **la opción queda apagada**. En instrucciones el coste queda por debajo del 3 % en las cinco escenas, pero el criterio del roadmap es el P50 en tiempo, y en esta máquina el tiempo de `texto` varía entre pasadas más que la diferencia que se busca (de 9,8 a 15 ms en seis pasadas). La decisión de activarla por defecto se toma con la medida de tiempo en un equipo estable.

### Partición del núcleo (T1.2, paso 2)

`render_impl` (`native/src/rendering/software/render_kernel.h`) ya no es una sola función. Quedó en dos componentes con una frontera explícita:

| Componente | Responsabilidad | Entrada | Salida |
| --- | --- | --- | --- |
| `plan_frame` | Admisión de lo que este rasterizador sabe pintar, geometría en píxeles de dispositivo, recortes y cobro del trabajo | Comandos preparados, máscaras de glifos, tamaño de la superficie | `FramePlan`: lista de dibujo en orden de pintado y cuentas del cuadro. No toca la superficie |
| Pasada de pintado (resto de `render_impl`) | Rasterizado, capas de opacidad, confirmación o descarte del cuadro | `FramePlan` y la superficie candidata | Píxeles y métricas |

Es una extracción sin cambio de comportamiento: el cuerpo de cada pasada es el mismo código de antes y lo único nuevo es la estructura que las une. La pasada de pintado no lee ya ningún comando preparado salvo por los punteros que la lista de dibujo guarda (degradado, bordes e imagen).

El paso 3 (arriba) sustituye la entrada de esta pasada por el cuadro resuelto, detrás de una opción. Por eso `plan_frame` es, en el diseño final, la parte específica del backend de software (su admisión y su bajada a lista de dibujo), y el resolvedor es la parte común con la GPU.

## 13. Criterio de aceptación de T1.1

- PASS si el diseño expresa las 19 etiquetas sin campos específicos de un backend: se cumple, sección 6.
- Validación estructural y volcado estable con prueba: se cumplen, secciones 7 y 8.
- Métrica de bytes por operación: medida sobre el cuadro de muestra y sobre cuadros reales, secciones 9 y 12.
- Documento aprobado: **pendiente de tu revisión.**
