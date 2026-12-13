# Cuadro resuelto del render propio (T1.1)

Estado: **propuesta, versión 1 del formato, pendiente de aprobación.** Los tipos, la validación y el volcado están en `native/src/rendering/resolved/resolved_frame.h` y su prueba en `native/tests/test_resolved_frame.cpp`. Nada del núcleo lo usa todavía: conectarlo es la tarea T1.2.

## 1. Qué es y para qué

Hoy `render_impl` (`native/src/rendering/software/render_kernel.h`) hace dos trabajos en la misma función: en una primera pasada interpreta los comandos, resuelve geometría, recortes y capas y cobra el presupuesto de CPU; en una segunda pasada pinta. Lo que une las dos pasadas es `DrawData`, una estructura privada que mezcla datos del dibujo con datos que solo le sirven a la CPU (máscaras de glifos ya rasterizadas, punteros a píxeles de imagen, sigma en píxeles, índices de evento).

El cuadro resuelto es esa frontera hecha pública y limpia: lo que hay que pintar, ya decidido, sin nada que dependa de quién lo pinta. El resolvedor lo produce una vez por cuadro; el rasterizador de CPU, el backend de Direct3D 11 y un futuro backend de Vulkan lo consumen sin volver a leer la display list.

## 2. Reglas del formato

1. **Ningún campo dice quién va a pintar.** No hay costes de CPU, punteros a píxeles, formatos de textura ni identificadores de un API gráfico. Lo que un backend no sepa pintar lo rechaza él con su motivo (T1.3), no el formato.
2. **Recursos por identidad.** Las imágenes y las fuentes se nombran con un identificador de 128 bits derivado de su contenido. Cada backend guarda su propia copia (píxeles en memoria, textura, atlas) en el gestor de recursos de T1.6.
3. **Tablas planas con índices.** Una cabecera común de 20 bytes por operación y una tabla por tipo de carga. No hay memoria propia por operación, y cada tabla ya tiene la forma de un flujo de instancias.
4. **Todo tipado y validable.** `validate()` comprueba la estructura completa antes de que un backend la toque.
5. **Versión propia.** `format_version` sube cuando cambia el significado o la forma de un campo. No es parte de la ABI pública.

## 3. Modelo de coordenadas

- El cuadro mide `width` × `height` píxeles de dispositivo.
- Cada operación nombra un **nodo de transformación**. Su geometría está en el espacio local de ese nodo y la matriz `device` del nodo la lleva a píxeles de dispositivo. La escala del dispositivo vive en el nodo raíz, así que no hay un segundo sitio donde aplicarla.
- La convención de matriz es la de `aether_transform_matrix`: `x' = x*m11 + y*m21 + dx`, `y' = x*m12 + y*m22 + dy`.
- Cada nodo guarda `local` (hacia su padre) y `device` (acumulada). `device` es la que manda al pintar; `validate()` comprueba que coincide con `local` compuesta con la del padre. Guardar las dos permite que el compositor mueva un scroll recalculando solo las acumuladas, sin volver a resolver (T1.9).
- La geometría va en `double`. El núcleo actual calcula en `double` y la separación de T1.2 tiene que dar los mismos bytes; un backend de GPU convierte a `float` al llenar sus instancias.
- Los colores llegan sin premultiplicar, en [0,1], tal como salen de la display list. El formato no convierte espacios de color.

## 4. Tablas

| Tabla | Contenido |
| --- | --- |
| `transforms` | Árbol de transformaciones. El nodo 0 es la raíz. Un nodo puede estar ligado a un scroll. |
| `scrolls` | Identificador del scroll y su desplazamiento actual. |
| `clips` | Cadena de recortes. Cada nodo tiene su forma (rectángulo, radios elípticos por esquina, transformación) y un rectángulo conservador en píxeles de dispositivo de toda la cadena. |
| `gradients`, `stops` | Degradados lineales con su caja, dirección y paradas. |
| `images`, `fonts` | Recursos que usa el cuadro, por identidad. |
| `glyphs` | Identificador de glifo y posición relativa al origen de su tirada. |
| `filter_steps` | Pasos de filtro (desenfoque, brillo, contraste, saturación). |
| `chunks` | Rangos de operaciones con el identificador de trozo de pintado del motor. Pueden anidarse. |
| `operations` | La lista ordenada de pintado: tipo, papel, transformación, recorte, opacidad e índice de su carga. |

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
| `DRAW_TEXT_GRADIENT` | `glyphs` con pintura degradada. |
| `PUSH_CLIP` / `POP_CLIP` | Un nodo nuevo en `clips`, hijo del recorte vigente. Las operaciones de dentro lo nombran; no quedan operaciones de apilar y desapilar. |
| `FILL_BORDER_SIDE` | Los lados consecutivos de una misma caja se agrupan en un `borders`. |
| `DRAW_TEXT_SHADOW` | `glyphs` con el origen desplazado, color de la sombra y radio de desenfoque. Comparte los glifos de su texto. |
| `DRAW_BACKGROUND_IMAGE` | `image`; la imagen entra en `images` por identidad. |
| `APPLY_BACKDROP_FILTER` | `backdrop_filter`; la lista del motor va a `filter_steps`. |
| `PUSH_TRANSFORM` / `POP_TRANSFORM` | Un nodo nuevo en `transforms`, hijo del vigente. |
| `PUSH_SCROLL_OFFSET` / `POP_SCROLL_OFFSET` | Un nodo de transformación ligado a una fila de `scrolls`. |
| `DRAW_SCROLLBAR_CHROME` | Varios `fill` con papel de pista, pulgar o esquina. El comando público solo trae geometría, así que el color lo fija el resolvedor, en un único sitio para todos los backends. |
| `BEGIN_PAINT_CHUNK` / `END_PAINT_CHUNK` | Una fila en `chunks` con el rango de operaciones. |

Las 19 etiquetas tienen traducción y ninguna necesita un campo de un backend. Además, los grupos de opacidad de la ruta HTML directa (`BeginOpacity` y `EndOpacity` del modelo de preparación) se traducen a `begin_layer` y `end_layer`.

El formato expresa cosas que el rasterizador de CPU todavía rechaza con motivo (rotaciones, radios distintos por esquina, sombras interiores, imágenes, filtros). Eso es intencionado: que el formato las exprese no las da por hechas, y cada backend sigue rechazando lo que no pinta bien.

## 7. Validación

`validate(frame)` devuelve el primer defecto con su código, la tabla y la fila, o nada si el cuadro es coherente. Comprueba versión, dimensiones, límites, números finitos y en rango, índices, orden de padres, coherencia de las matrices acumuladas, que un nodo de scroll sea una traslación, rectángulos no invertidos, radios no negativos, colores y opacidades en [0,1], paradas ordenadas, rangos de glifos y de pasos de filtro, origen de imagen dentro de la imagen, que cada operación tenga la carga de su tipo, capas equilibradas y trozos bien anidados.

La prueba construye un cuadro con la traducción de las 19 etiquetas, comprueba que valida y aplica 61 defectos distintos; cada uno debe detectarse con su código.

## 8. Volcado de depuración

`dump(frame)` escribe un texto con una fila por línea. Cada número sale con la forma decimal más corta que lo recupera exacto (`std::to_chars`), así que dos cuadros dan el mismo texto si y solo si son iguales campo a campo, con cualquier compilador conforme. `fingerprint(frame)` es el FNV-1a de 64 bits de ese texto.

La prueba compara el volcado del cuadro de muestra con `native/tests/golden/resolved-frame-v1.txt` byte a byte y comprueba que cambiar un campo en su último bit cambia el texto. En T1.2 este volcado sirve para comparar el cuadro resuelto de una misma escena entre commits.

## 9. Tamaño

Medido con GCC 13 en Linux de 64 bits:

| Pieza | Bytes |
| --- | --- |
| Cabecera de operación | 20 |
| `Fill` | 120 |
| `Stroke` | 128 |
| `Borders` | 272 |
| `BoxShadow` | 152 |
| `ImageDraw` | 72 |
| `GlyphRun` | 80, más 24 por glifo |
| `BackdropFilter` | 104 |
| `Layer` | 40 |
| Nodo de transformación | 104 |
| Nodo de recorte | 136 |

Una caja con relleno cuesta 140 bytes y una tirada de 10 glifos 340. El cuadro de muestra de la prueba (14 operaciones de todos los tipos, con sus tablas) ocupa 2.700 bytes. No hay todavía medida sobre escenas reales: llega con T1.2, cuando el resolvedor exista.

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

## 12. Criterio de aceptación de T1.1

- PASS si el diseño expresa las 19 etiquetas sin campos específicos de un backend: se cumple, sección 6.
- Validación estructural y volcado estable con prueba: se cumplen, secciones 7 y 8.
- Documento aprobado: **pendiente de tu revisión.**
