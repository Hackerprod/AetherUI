# Render propio: backend GPU con Direct3D 11 (Fase 6)

Estado: T6.1 a T6.4, T6.5 (texto con atlas de glifos A8), T6.6 (degradados
lineales), T6.9 (recortes con radio) y la primera parte de T6.7 (sombras
exteriores rectangulares) hechos en Linux y bajo Wine; faltan las sombras con
radios, las interiores y las imágenes (resto de T6.7 y T6.8). Probado en Linux (pruebas sin GPU) y bajo Wine (Direct3D 11 de
Wine sobre llvmpipe). **Nada de esto está probado todavía en Windows real**; la
sección "Probar en Windows" dice cómo hacerlo.

## Qué hay

```
native/src/rendering/gpu/
  gpu_capabilities.h       capacidades que publica el backend (resolved::BackendCapabilities)
  draw_list.h              lista de dibujo: figuras por instancia y comandos (tramos, capas)
  glyph_atlas.h            atlas de máscaras A8: estantes en páginas de 1024x1024, desalojo por página
  encoder.h/.cpp           cuadro resuelto -> lista de dibujo; mismas reglas y rechazos que la CPU
  backdrop_passes.h        pasadas de un filtro de fondo (T6.11), para el dispositivo y el emulador
  list_damage.h/.cpp       repintado parcial: qué cambia entre dos listas y qué parte de la lista lo repinta
  emulator.h/.cpp          ejecuta en C++ la misma fuente que el pixel shader (solo pruebas)
  rhi/device.h             interfaz de dispositivo, destinos y presentación, sin tipos de D3D
  d3d11/d3d11_device.*     implementación Direct3D 11 (único sitio con tipos de D3D11 y DXGI)
  shaders/coverage.hlsli   matemática de cobertura y mezcla, compartida HLSL y C++
  shaders/hlsl_compat.h    lo mínimo de HLSL en C++ para compilar coverage.hlsli
  shaders/shape.hlsl       figuras: VS de tira de 4 vértices por instancia, PS de rellenos, bordes, glifos y degradados
  shaders/border_arc.hlsl  PS de bordes con radios y lados discontinuos o punteados (AE_ARC_MODE 1)
  shaders/backdrop*.hlsl*  filtro de fondo: pasadas intermedias y la figura que lo aplica
  shaders/composite.hlsl   composición de capas con opacidad
  shaders/compiled/*.h     DXBC embebido (generado, va en el repositorio)
  hlslc/hlslc.cpp          compilador de shaders sobre d3dcompiler_47
  gpu.cmake                objetivos y pruebas
native/tests/
  test_gpu_encoder.cpp         Linux: codificador + emulación frente a la CPU
  test_gpu_shader_sources.cpp  Linux: el DXBC corresponde a las fuentes actuales
  test_gpu_damage.cpp          Linux: el repintado parcial es el entero, con 1, 2 y 3 búferes
  gpu_sequences.h              cuadros que cambian poco a poco, para las pruebas del repintado parcial
  gpu_scenes.h                 escenas compartidas por la prueba de Linux y la de Windows
  gpu_d3d11_selftest.cpp       Windows: dispositivo real frente a CPU y emulación
  gpu_d3d11_demo.cpp           Windows: ventana animada con tiempos por cuadro
```

El camino de un cuadro es el mismo que el de la CPU hasta el cuadro resuelto:
comandos de pintura, cuadro preparado, `resolved::resolve`. Después
`gpu::encode` produce una `DrawList` y `Device::render` la pinta. No hay lógica
de CPU duplicada: el codificador lee las tablas planas del cuadro resuelto
(transformaciones, recortes, capas) y solo convierte geometría.

## Decisiones

**Cobertura analítica igual a la CPU, no SDF.** El pixel shader calcula la
misma cobertura que `software/render_kernel.h`: área exacta del rectángulo
recortado y, para figuras redondeadas, el mismo atajo de banda central o las
mismas 16×16 muestras por píxel en las esquinas. Después cuantiza igual
(`floor(v*255+0.5)` y `(a*b+127)/255`) y mezcla en enteros. Con eso la GPU da
los mismos bytes que la CPU salvo el redondeo de float32, en vez de un
antialias "parecido". La función de distancia sería más barata en las
esquinas, pero no cumpliría la tolerancia de T6.15 frente a la CPU sin una
segunda definición de cobertura. Si el coste de las esquinas importa en Windows
real, se puede poner el atajo por distancia detrás de una capacidad y medirlo.

**Una sola fuente para el shader y su emulación.** `coverage.hlsli` compila
como HLSL y como C++ (`hlsl_compat.h` da `uint`, `floor`, `clamp`, etc.). La
prueba de Linux ejecuta esa fuente sobre la `DrawList` real, así que vigila la
matemática del shader sin GPU.

**Atributos por instancia, sin búferes estructurados.** Cada figura es una
instancia de 176 bytes (`ShapeInstance`) que entra por el ensamblador de
entrada con `D3D11_INPUT_PER_INSTANCE_DATA`. Se eligió así porque el
compilador de Wine (vkd3d) no admite `StructuredBuffer` ni `Buffer<>`, y era
la única forma de compilar y probar los shaders aquí. En Direct3D 11 no cuesta
nada: un `DrawInstanced` por tramo de figuras.

**Coordenadas locales a un origen entero.** Cada figura lleva su caja de
píxeles (`box`) y sus rectángulos relativos a la esquina de esa caja, para que
float32 no pierda precisión lejos del origen.

**Capas por profundidad.** Una textura BGRA8 del tamaño del destino por nivel
de anidamiento, reutilizadas entre cuadros (8 niveles como máximo, como la CPU).
`EndOpacity` compone con un triángulo a pantalla completa y la misma mezcla
entera que la CPU.

**Shaders precompilados en el repositorio (desviación de T6.3).** El roadmap
pide compilar en tiempo de compilación con `fxc` del Windows SDK. Aquí no hay
Windows, así que el DXBC lo genera `hlslc` bajo Wine (d3dcompiler_47 de Wine,
que es vkd3d-shader) y va en `shaders/compiled/`. La biblioteca no necesita
compilador en tiempo de ejecución. Cada cabecera guarda el hash de sus fuentes
y qué compilador la generó; `aether.gpu-shader-sources` falla en Linux si una
fuente cambia sin regenerar. En Windows, el objetivo
`aether_gpu_regenerate_shaders` regenera con el d3dcompiler_47 del sistema; el
DXBC generado por vkd3d no está probado todavía en Windows real.

**Presentación (T6.2).** `CreateSwapChainForHwnd` con `FLIP_SEQUENTIAL`, si no
`FLIP_DISCARD`, si no el modelo clásico `DISCARD`; BGRA8, dos búferes, vsync
configurable (`PresentMode`), `ResizeBuffers` al cambiar de tamaño, y los
errores de dispositivo quitado o reiniciado se informan como `device_lost`. Sin
subida de píxeles: por cuadro solo sube el búfer de instancias. Lo que cambia
se presenta con `Present1` y sus rectángulos de daño; si el sistema no los
admite, entero. `DXGI_STATUS_OCCLUDED` cuenta como bien, pero ese cuadro no se
da por mostrado y lo que guardaban los búferes deja de valer.

**Repintado parcial (T6.17).** Un cuadro distinto del que se ve repinta solo
las cajas que cambian. `ListDamage` compara la lista de dibujo con la del
último cuadro presentado con el mismo algoritmo que la CPU
(`software/damage.h`): alinea las dos listas y el daño es la unión, en hasta
ocho cajas, de los elementos sin pareja. La clave de una figura son los 192
bytes de su instancia con los índices a la textura de datos (colores de borde,
geometría de discontinuos y punteados, paradas, curvas de recorte, baldosas de
sombra) sustituidos por su contenido, así que insertar algo antes no ensucia lo
de después. Un glifo, una baldosa o una imagen cuyo sitio del atlas se sube en
este mismo cuadro cuenta como cambiado, porque el sitio pudo ser de otra cosa.
Un tipo de figura que la comparación no conoce se repinta siempre.

`FLIP_SEQUENTIAL` conserva lo que se pintó en cada búfer. Con dos, el trasero
guarda el cuadro de hace dos presentaciones (`buffer_age`), y se repinta el
daño de este cuadro más el del anterior. Se repinta entero cuando no se sabe
qué guarda el búfer: los dos primeros cuadros, tras cambiar de tamaño, tras
perder el dispositivo, tras un cuadro que pintó la CPU, tras una presentación
que el sistema no mostró, con `FLIP_DISCARD` o `DISCARD`, y cuando el daño
llega al 85 % de la ventana.

`gpu::cut` saca de la lista lo que toca cada caja, en su orden, y
`Device::render_cut` lo pinta: borra las cajas con `ClearView`, limita cada
llamada con la tijera y abre, borra y compone solo la parte de cada capa que
hace falta. Los shaders no cambian: un píxel repintado pasa por las mismas
operaciones, con los mismos valores, que en el cuadro entero.

*Filtros de fondo.* Un elemento que lee lo ya pintado debajo necesita que su
alcance se repinte entero, porque el búfer guarda el resultado final y no lo
que había debajo en su momento. `ListDamage::describe` tiene el sitio donde
apuntar `{caja, radio}` en `Keys::readers`; `close_over_readers` amplía el daño
hasta que ningún alcance queda a medias y cabe en una sola caja. Hoy ninguna
figura lo usa.

*Lo que no hace.* No compone el scroll copiando píxeles, como la CPU desde T5.4:
al desplazar, repinta la zona desplazada. No conserva capas entre cuadros. Un
cuadro que pinta la CPU se sube entero.

*Para medir y comprobar.* `AETHER_GPU_FULL_REPAINT=1` repinta siempre entero.
`AETHER_DAMAGE_VERIFY=1` compara cada repintado parcial con el entero, dentro
de la aplicación, y avisa por stderr. Las dos se leen al crear la superficie.

**Bordes con esquinas rectas (T6.4, segundo paso).** Un grupo de bordes es
una figura más del mismo shader (`ShapeKind::border` en `flags[2]`), con la
caja exterior, la interior, el grosor y el color de cada lado y los cuatro
estilos. El pixel shader hace lo que hace la CPU muestra a muestra: 16×16
muestras por píxel recortado, el lado dueño de cada una por los mismos
cuadriláteros y la misma prioridad (arriba, derecha, abajo, izquierda),
discontinuo, punteado, doble, groove, ridge, inset y outset con las mismas
fórmulas que `software/border_math.h`, y la cuantización propia de los bordes
(`sa = byte(suma_a · área / 256)`, cada canal `min(sa, byte(...))`), que no es
la de los rellenos. De los atajos de la CPU solo usa el de banda de un lado
liso, que no cambia el resultado. El codificador parte cada grupo en hasta
cuatro tiras sin los píxeles enteros dentro de la caja interior, para no
lanzar el shader sobre el hueco de una tarjeta grande.

**Bordes con radios (T6.4, tercer paso).** Liso, doble, groove, ridge, inset y
outset con radios uniformes, por esquina o elípticos se pintan con el mismo
algoritmo que `software/render_kernel.h`: cada muestra cuenta si cae dentro de
las esquinas exteriores y fuera de las interiores; el lado dueño dentro de las
cajas de esquina interiores lo decide la diagonal del vértice exterior al
interior (empates al índice menor, lados de grosor cero excluidos); doble,
groove y ridge usan los contornos interiores de la CPU (radios reducidos a
`max(0, R - w)`). Los atajos son los de la CPU: un píxel dentro de la caja
interior y fuera de sus esquinas se salta, y la banda de un lado liso solo
vale fuera de las cajas de esquina exteriores. El hueco que se le quita al
grupo se encoge por los radios, a lo ancho o a lo alto según cuál deje más
área. Los colores de los cuatro lados ya no caben en la instancia (que lleva
los radios exteriores e interiores), así que van en una textura de datos
`R32G32B32A32_FLOAT` de 1024 de ancho (`DrawList::data`, 4 texeles por grupo),
y la instancia guarda el índice de su registro. Se eligió textura porque el
compilador del proyecto (vkd3d bajo Wine) no acepta `Buffer<>` ni
`StructuredBuffer`; tampoco tiene `atan2` ni `atan`, que harán falta escritas
a mano para el discontinuo con radios. Radios que no caben se rechazan
(`border_radii`), como en la CPU.

**Discontinuo con radios (T6.4, cuarto paso).** La CPU mide la posición a lo
largo del lado en longitud de arco sobre el contorno exterior redondeado
(`software/rounded_dash.h`). El codificador llama a ese mismo
`rounded_dash::make` (en double, sin copiar su lógica) y deja la geometría en
la textura de datos, detrás de los colores del grupo: cuatro esquinas con sus
tablas de 33 nodos (ángulo y longitud acumulada) y cuatro lados, 82 texeles,
con las posiciones relativas a la esquina de la caja exterior. El shader solo
evalúa: búsqueda en la tabla, Gauss-Legendre de 4 puntos y el ángulo de la
muestra. vkd3d no tiene `atan2`, así que el ángulo (siempre en el primer
cuadrante) sale de una aproximación de orden bajo y dos pasos de Newton con
`sin` y `cos`, que dejan el error en el del float.

**Punteado con radios (T6.4, quinto paso).** La CPU reparte discos de
diámetro el grosor sobre la línea media del borde (`software/rounded_dot.h`),
con los centros de las esquinas colocados por bisección sobre la longitud de
arco. El codificador llama a ese mismo `rounded_dot::make` (con los mismos
rechazos: `border_radii` si dos esquinas se pisan, `dashed_border` si hay
demasiados puntos o el grosor no llega a 1/64) y deja en la textura de datos,
detrás de los colores y, si la hay, de la geometría del discontinuo, 16
texeles con los datos de cada lado (paso, tramo recto, línea media) y los
centros de las esquinas, dos por texel, relativos a la caja exterior. El
shader prueba solo los candidatos de la muestra, como `rounded_dot::paints`:
hasta cuatro centros del tramo recto (el paso es de al menos 1,5 grosores) y
los de las esquinas a partir de una búsqueda binaria. Un lado cuyas dos
esquinas son rectas sigue con `ae_dot`. `flags.y` lleva un bit por registro
(1 discontinuo, 2 punteado); cualquiera de los dos manda el grupo a
`border_arc_ps`.

**Recortes con radio (T6.9).** Igual que la CPU de T4.7, cada figura dentro
de recortes con radio lleva la cadena entera de curvas activas (todos los
antepasados con radios, el más interior primero), no solo la última. El
codificador escribe cada cadena una vez en la textura de datos, 4 téxeles por
curva: caja relativa a un origen entero, radio uniforme o marca de elíptica, y
los ocho radios. La figura lleva en `ShapeInstance::clip` el primer float del
registro, el número de curvas y el origen del registro respecto a su caja (en
enteros, para que la resta sea exacta en float). El shader repite la prueba de
la CPU: un píxel central en todas las curvas (dentro de la banda de radio, o
fuera de las esquinas en las elípticas) no paga nada; el resto de los
rellenos se calcula con la misma área conjunta de 16×16 muestras (figura, sin
hueco y dentro de todas las curvas) y los bordes recortados pierden el atajo
de banda y prueban cada muestra contra la cadena. Las capas no se recortan,
como en la CPU.

**Texto (T6.5).** El codificador recibe las mismas máscaras A8 que
`software::render_general` (`gpu::GlyphInputs`: la lista de máscaras y, si se
quiere conservar entre cuadros, un `GlyphAtlas`) y sigue las reglas de la rama
general de texto de la CPU: posición de la rejilla en 1/64 de píxel con
`llround`, fase de cuarto de píxel por glifo, caja de la máscara desde sus
apoyos, recorte con la intersección del recorte activo. Cada glifo es una
instancia `ShapeKind::glyph` con su caja recortada, la caja de la máscara, la
posición de la máscara en el atlas y el color. Los rechazos son los de la CPU:
sin máscaras `resource`, una que falta `missing_mask`, nula o repetida
`invalid_mask`, pintura que no es sólida u opacidad de capa en el comando
`command`, sombra con desenfoque `text_shadow`, posición fuera de ±65536
`text_position`, demasiados glifos o bytes `limit_exceeded`.

Las máscaras van al atlas por valor (fuente por su hash, cara, tamaño, opciones,
glifo y fase), no por objeto: dos objetos de fuente con el mismo hash, cara,
tamaño y opciones comparten máscara. El atlas tiene hasta 8 páginas de
1024×1024 téxeles R8 (una `Texture2DArray` en el dispositivo) empaquetadas por
estantes; cuando no cabe una máscara y no quedan páginas, vacía la página
usada hace más tiempo que no use el cuadro actual. La lista lleva las subidas
(`DrawList::atlas_uploads`) y el estado del atlas que supone
(`DrawList::atlas`: identidad del atlas y número de cuadro). El dispositivo
guarda las páginas entre cuadros y solo acepta una lista que sigue a la última
que dibujó con ese atlas, la primera de un atlas o la misma otra vez; si quien
llama codifica una lista y no la dibuja, la siguiente sale `invalid` y hay que
vaciar el atlas (`GlyphAtlas::clear`) y volver a codificar. Si la codificación
falla, el atlas olvida las entradas nuevas de ese cuadro.

El pixel shader lee la máscara con `Load` (sin filtrado), aplica la cobertura
de área de la caja recortada como la CPU (`floor(máscara × área + 0,5)`) y,
dentro de un recorte con radio, si el píxel no es central, la misma cuenta de
16×16 muestras que los rellenos. Diferencia conocida: la GPU no distingue una
sombra de texto sin desenfoque del propio texto, así que no aplica el límite de
desplazamiento de sombra de la CPU (`text_shadow_max_offset`, 8192 px); una
sombra más lejos que eso se pinta en la GPU y se rechaza en la CPU.

**Sombra de texto difusa y texto con degradado (T4.8 y T4.5).** No tienen
shader ni figura propios. La ruta general los calcula una vez al resolver el
texto (`general/text_effects.h`) y los entrega como algo que el codificador ya
sabe pintar: la sombra desenfocada, como baldosas A8 (hasta 512×256) que son
los glifos de una fuente fabricada para ella, así que van al atlas de glifos
con el color de la sombra; el degradado, como baldosas BGRA8 premultiplicadas
(hasta 1024×512) a un téxel por píxel, así que van al atlas de imágenes. La
CPU pinta esas mismas baldosas, y por eso los dos caminos dan los mismos
bytes. La identidad de cada baldosa es su contenido (texto, fuente, tamaño,
desenfoque o paradas, fase), y no su sitio en la página: desplazar o repintar
no recalcula ni vuelve a subir nada. La primera vez cuesta CPU, menos de 1 ms
en una línea normal. Se eligió así por la medida de las sombras de caja: el
desenfoque por píxel en el shader salió mucho más lento que la máscara
guardada en el atlas.

**Letras grandes.** El rasterizador rechaza un glifo de más de 128 px, y antes
uno con muchas aristas, porque reserva el peor caso; esas letras no se
pintaban. Ahora el host de texto las rasteriza en baldosas de 256×256 (solo
las que se ven y tienen tinta) y cada una entra como un glifo más de la misma
fuente, con su número en los 16 bits altos del `glyph_id`. Para el codificador
y para la CPU son máscaras normales, y caben en las páginas del atlas a
cualquier tamaño.

**Degradados lineales (T6.6).** Un relleno con degradado es una figura más
(`ShapeKind::gradient`) con la misma caja, radios y recorte que un relleno
sólido; el codificador aplica los rechazos de la CPU en su orden (coordenadas
del relleno y de la caja del degradado si hay desplazamiento, radios con
`non_uniform_gradients`, caja original si hay radios). Las paradas van en la
textura de datos como un registro por figura: los offsets (rellenos hasta
múltiplo de 4) y después un texel por parada con el color premultiplicado.
La instancia lleva `t` como función lineal del píxel local
(`t = t0 + x·kx + y·ky`, calculada en double en el codificador con la misma
longitud `w·|dx| + h·|dy|` que `gradient_sample`) y la opacidad del comando.
El shader sigue a `gradient_pixel_interior` de la CPU: un píxel entero dentro
del relleno, central respecto a las esquinas y al recorte con radio, y sin
ninguna parada estrictamente dentro de su intervalo de `t`, toma una muestra en
el centro; los demás, las 16×16 muestras dentro de la figura y del recorte,
escaladas por el área. La búsqueda de parada (el `upper_bound` de la CPU)
arranca en la de la muestra anterior. Diferencia con la CPU: interpola en
float y no en double, así que un canal puede caer al otro lado del redondeo
(1/255).

**Sombras exteriores rectangulares (T6.7).** Una sombra es una figura más
(`ShapeKind::shadow`): `rect` es la intersección del recorte con el soporte de
la sombra (la caja fuente más 4 sigma), `original` la caja fuente (la del
elemento con su expansión y desplazamiento), `inner_original` la caja del
elemento, que la sombra no pinta, e `inner[0]` sigma (la mitad del radio de
desenfoque). El codificador aplica los rechazos de la CPU en su orden: forma
(interior o con radios, `shadow_shape`), recorte con radio sin
`shadows_in_rounded_clip`, extensión (`shadow_extent`, más de 8192), caja fuera
de rango, desenfoque (`shadow_blur`, más de 64 o entre 0 y 1) y coordenadas de
la caja fuente y de su soporte. La cobertura es la de la CPU, separable: en
cada eje la integral de la gaussiana en el píxel, y total menos la parte bajo
la caja del elemento. La CPU integra con Gauss-Legendre de 16 nodos en double;
el shader usa la primitiva exacta de Phi (`u·Phi(u) + phi(u)`) con erfc de
Abramowitz-Stegun 7.1.26 en float, restando de la longitud la cola por encima
del borde para no perder bits lejos de él. Bajo un recorte con radio, un píxel
que no es central al recorte suma 16 subfilas: en cada una, el tramo del
recorte da el intervalo de celdas de 1/16 cuyo centro cae dentro y la sombra
separable en esa banda, como `clipped_shadow` de la CPU. Las sombras con
radios (`rounded_shadows`) y las interiores siguen rechazadas con el motivo y
el índice de la CPU.

**Doce pixel shaders.** Desde T6.7 se añaden `shadow_ps` (53 KB) y
`shadow_clip_ps` (128 KB) a los diez de abajo. El dispositivo elige entre seis
tipos (relleno, borde, borde con arco, glifo, degradado, sombra) por dos (con o
sin recorte con radio).

**Diez pixel shaders.** Desde T6.6 se añaden `gradient_ps` (63 KB) y
`gradient_clip_ps` (148 KB) a los ocho de abajo. El dispositivo elige entre
cinco tipos (relleno, borde, borde con arco, glifo, degradado) por dos
(con o sin recorte con radio).

**Ocho pixel shaders.** Desde T6.5 se añaden `glyph_ps` (4 KB) y
`glyph_clip_ps` (29 KB) a los seis de abajo.

**Seis pixel shaders.** Las figuras dentro de un recorte con radio usan una
variante `_clip` de cada shader (`AE_CLIP_MODE`), para que las que no tienen
recorte no paguen ese código: `shape_clip_ps` (62 KB), `border_clip_ps`
(104 KB) y `border_arc_clip_ps` (152 KB). El dispositivo elige la variante
por figura (tipo × recortada) y solo cambia de shader cuando cambia.

**Tres pixel shaders.** Con un solo pixel shader, el código del arco iba en
el mismo programa que los rellenos; bajo llvmpipe, que ejecuta las dos ramas
de cada `if`, la demo pasó de 53 a 127 ms por cuadro, y en una GPU real ese
código le quita registros y ocupación a todo. Ahora hay `shape_ps` (rellenos
y trazos, 21 KB), `border_ps` (bordes, 78 KB) y `border_arc_ps` (bordes con
radios y lados discontinuos o punteados, 127 KB), los dos últimos de la misma fuente con
`AE_ARC_MODE` (el emulador usa el modo que decide por grupo). El dispositivo
parte cada tramo de figuras en tramos de un solo tipo y cambia de shader solo
cuando cambia el tipo.

**Dispositivo (T6.1).** Nivel 11_1 o 11_0, hardware con reserva WARP (o
`--warp` / `--hardware` forzados), capa de depuración opcional con cola de
mensajes (`debug_messages`), información del adaptador. Ningún tipo de D3D11
fuera de `gpu/d3d11/`.

## Qué pinta y qué rechaza

Pinta: rellenos y trazos de color sólido, con radio uniforme, por esquina y
elípticos; grupos de bordes con esquinas rectas en los ocho estilos de la CPU
(liso, discontinuo, punteado, doble, groove, ridge, inset, outset), con lados
ausentes o de grosor distinto; bordes con radios en liso, discontinuo,
punteado, doble, groove, ridge, inset y outset; recortes rectangulares y
con radio (uniforme, por esquina, elíptico y anidados, con rellenos, trazos,
bordes y capas dentro); rellenos con degradado lineal (cualquier dirección, paradas duras, opacidad,
con radios uniformes, por esquina y elípticos, en recortes, capas y con scroll);
sombras exteriores rectangulares con desenfoque, expansión y desplazamiento,
también bajo recortes con radio, en capas y con scroll;
texto de color sólido con máscaras A8 de la CPU,
dentro de recortes rectangulares y con radio, en capas y con scroll; sombras
de texto con y sin desenfoque y texto con degradado; traslaciones y scroll; capas de opacidad;
filtros de fondo (`blur`, `brightness`, `contrast` y `saturate`, ver abajo);
densidades 1, 1,25, 1,5 y 2.

Rechaza con el mismo motivo y el mismo índice de comando que la CPU estrechada
a estas capacidades: transformaciones que no son traslaciones, radios de
figuras o recortes que no caben, trazos degenerados, bordes cuyos radios no caben o cuyas esquinas
punteadas se pisan (`border_radii`), discontinuos y punteados con radios fuera de límites, bordes sin hueco, densidad
1,75, más de 8 capas anidadas, sombras con radios o interiores
(`shadow_shape`), demasiado extensas (`shadow_extent`) o desenfocadas fuera de
límites (`shadow_blur`). Lo que la CPU pinta y la GPU todavía no (imágenes,
texto con pintura que no es sólida) sale como rechazo `command` en su índice;
las sombras con radios salen como `shadow_shape` porque la GPU no declara
`rounded_shadows`. En ambos casos quien llama puede caer a la CPU.

### Filtro de fondo (T6.11)

Cada filtro es una orden `CommandKind::backdrop` con su figura y su
`gpu::Backdrop`. El dispositivo copia a una textura la zona del destino que lee
(`filters::read_box`), la reduce a la mitad tantas veces como diga
`filters::Blur::shift`, la desenfoca en horizontal y en vertical y dibuja la
figura, que amplía el resultado, le aplica los colores y sustituye el destino en
la parte que cubre. Con sigma de 4 px o más, el desenfoque trabaja sobre una
imagen reducida, así que cuesta menos que uno pequeño. En su propio grupo de
opacidad, la copia es lo de debajo de la capa con la capa encima
(`filters::GroupStart`, la misma regla que la CPU).

`Backdrop::read` son los píxeles de los que depende: un repintado parcial que
toque esa zona tiene que repintarla entera.

Dos desenfoques separados por un color se rechazan (`backdrop`) y los pinta la CPU.

## Medidas

Linux, GCC 13, `-O2 -ffp-contract=off`:

- `aether.gpu-encoder`, T6.7: 25 escenas de sombra más (5 fijas: sin
  desenfoque con expansión positiva y negativa, desenfoques de 1 a 30 con
  coordenadas fraccionarias, desenfoque 64 que cubre el elemento y sombra con
  la caja vacía, bajo recortes con radio uniforme y elíptico anidados, en una
  capa con traslación y con scroll; 20 aleatorias con rellenos y, a veces, un
  recorte con radio). En total 324 escenas, 541 de 6.220.800 píxeles distintos
  de la CPU, máximo 1/255. Rechazos con el motivo e índice de la CPU: sombra
  con radios e interior (`shadow_shape`), caja y desplazamiento de más de 8192
  (`shadow_extent`), desenfoque de 70 y de 0,5 (`shadow_blur`), caja y soporte
  fuera de rango (`coordinates`). Tres mutaciones del shader (sin la rama del
  recorte, cola mal escalada, sin restar la caja del elemento) hacen fallar
  5, 18 y 22 comprobaciones.
- `aether.gpu-encoder`, T6.6: 27 escenas de degradado más (7 fijas:
  horizontal, vertical y diagonal con transparencia, paradas duras, paradas
  iguales y caja propia más grande que el relleno, radios uniformes y
  elípticos, opacidad del comando y dentro de una capa, recortes con radio,
  traslación fraccionaria y scroll; 20 aleatorias con rellenos y recortes con
  radio alrededor). En total 299 escenas, 530 de 5.740.800 píxeles distintos de
  la CPU, máximo 1/255. Rechazos con el motivo e índice de la CPU: caja del
  degradado fuera de rango tras una traslación (`coordinates`), radio mayor
  que media caja y radios que no caben (`radii`).
- `aether.gpu-encoder`, T6.5: 28 escenas de texto más (8 fijas: rejilla
  entera, fases de cuarto de píxel, desplazamientos por glifo, recorte
  fraccionario, recortes con radio anidados y elípticos, capa con scroll,
  sombra sin desenfoque, borde de la ventana; 20 aleatorias), 328 glifos:
  emulación igual a la CPU en todos los píxeles. Más el atlas: un segundo
  cuadro igual no sube nada y pinta igual; con máscaras de 400×300 en cuadros de
  10, el atlas desaloja páginas y vuelve a subir lo desalojado; un cuadro que
  no cabe da `limit_exceeded` sin dejar entradas; una lista que salta un cuadro
  se rechaza. En total 272 escenas, 257 de 5.222.400 píxeles distintos de la
  CPU, máximo 1/255 (los mismos de antes).
- `aether.gpu-encoder`: 244 escenas de 160×120 (34 fijas, 15 de ellas de
  bordes, 8 con radios, 2 discontinuas y 2 punteadas, y 5 de recortes con
  radio; 60 aleatorias de figuras, 30 de bordes rectos, 30 de bordes con
  radios, 30 de bordes discontinuos con radios, 30 de punteados con radios y
  30 de hasta tres recortes con radio anidados con rellenos, trazos y bordes
  dentro, con semilla fija). Emulación del shader frente a la CPU: 257 de
  4.684.800 píxeles con alguna diferencia, máximo 1/255. Más los rechazos con el motivo e índice de la CPU
  (punteado con radios demasiado fino, radios que no caben y recortes con radios que no caben incluidos), los comandos que la GPU aún no pinta y el límite de 8 capas.
- `aether.gpu-shader-sources`: hashes y cabeceras DXBC de los quince shaders.

Wine 9.0 con wined3d sobre llvmpipe (Direct3D 11 de nivel 11_1 implementado
sobre OpenGL en CPU), en una máquina virtual sin GPU:

- `gpu_d3d11_selftest`, T6.7: las 324 escenas pasan; frente a la CPU, 6.459
  de 6.220.800 píxeles distintos, máximo 1/255; frente a la emulación, 5.924,
  máximo 1/255. Texto y atlas como en T6.5.
- `gpu_d3d11_selftest`, T6.6: las 299 escenas pasan; frente a la CPU, 5.937
  de 5.740.800 píxeles distintos, máximo 1/255; frente a la emulación, 5.407,
  máximo 1/255. Texto y atlas como en T6.5.
- `gpu_d3d11_selftest`, T6.5: las 272 escenas pasan, las 28 de texto con un
  atlas que dura toda la pasada (90 máscaras subidas, 1 página). Texto frente a
  la CPU: 46 píxeles distintos, máximo 1/255. La emulación del texto es exacta;
  la diferencia viene de la etapa fija de mezcla del dispositivo, que redondea
  la cobertura parcial a su manera, igual que en las figuras con borde suave.
  En total 5.271 de 5.222.400 píxeles distintos de la CPU y 5.014 de la
  emulación, máximo 1/255. Un cuadro que salta otro sale `invalid` en el
  dispositivo y, vaciado el atlas, vuelve a pintar como la CPU.
- `gpu_d3d11_selftest`, antes de T6.5: las 244 escenas pasan; frente a la CPU, 5.225 de
  4.684.800 píxeles distintos, máximo 1/255; frente a la emulación, 4.968,
  máximo 1/255. 20.000 figuras en 1024×768 iguales a la emulación salvo 1/255.
  Cadena de intercambio flip-discard, 30 presentaciones con y sin vsync, cambio
  de tamaño. `--warp` y `--debug` no prueban nada bajo Wine (no hay WARP ni
  capa de depuración real).
- `gpu_d3d11_demo`, T6.7: la barra superior proyecta una sombra desenfocada
  (radio de 4 a 16) sobre el contenido; 150 figuras en 3 llamadas, codificar
  0,42 ms de mediana, unos 138 ms por cuadro bajo llvmpipe.
- `gpu_d3d11_demo`, T6.6: las cabeceras de las tarjetas son degradados de tres
  paradas que giran; 145 figuras en 3 llamadas, codificar 0,42 ms de mediana,
  unos 141 ms por cuadro bajo llvmpipe (104 ms antes). llvmpipe paga en cada
  píxel del degradado también la rama de 16×16 muestras; una GPU real solo la
  paga en los bordes y donde cae una parada.
- `gpu_d3d11_demo`, 960×600, 149 figuras en 3 llamadas (con bordes de un
  lado, un muestrario de siete estilos y otro de siete con radios, punteado y
  discontinuo incluidos; desde T6.9 la rejilla de tarjetas va en un recorte
  con radio y la franja de color de cada tarjeta en otro, anidado): preparar y
  resolver 0,22 ms de mediana, codificar 0,28 ms, unos 104 ms por cuadro bajo
  llvmpipe (56 ms antes de los recortes con radio). llvmpipe ejecuta las dos
  ramas de cada `if`, así que cada píxel recortado paga el área conjunta de
  16×16 muestras aunque sea central; una GPU real solo la paga en los bordes
  de las curvas. Los tiempos de GPU bajo llvmpipe no dicen nada del
  rendimiento en una GPU real.

## Probar en Windows

Necesitas Windows 10 u 11 x64. Con una GPU de nivel 11_0 o mejor se prueba el
hardware; sin ella, WARP.

1. Compilar. Desde Linux: `native/scripts/gpu_cross_build.sh` (mingw-w64) deja
   `gpu_d3d11_selftest.exe` y `gpu_d3d11_demo.exe` en `build-gpu-win/`, sin DLL
   aparte. En Windows con Visual Studio 2022:
   `cmake -S native -B build -DAETHER_GPU_D3D11=ON` y
   `cmake --build build --config Release --target gpu_d3d11_selftest gpu_d3d11_demo`.
2. `gpu_d3d11_selftest.exe` en una consola. Debe terminar en `OK` con código 0.
   Imprime el adaptador, cuántos píxeles difieren de la CPU y el máximo, una
   línea `texto:` con las escenas de texto y el atlas, el tiempo de 20.000
   figuras y el modelo de presentación. Si algo falla,
   `gpu_d3d11_selftest.exe --dump fallos` guarda en `fallos\` las imágenes de la
   CPU y de Direct3D de cada escena que no pasa.
3. `gpu_d3d11_selftest.exe --warp` para el rasterizador por software de Windows.
4. `gpu_d3d11_selftest.exe --debug` para la capa de depuración. Necesita las
   "Herramientas de gráficos" de Windows (Configuración, Aplicaciones,
   Características opcionales). Debe terminar en `OK` sin líneas
   "capa de depuracion:".
5. `gpu_d3d11_demo.exe`: una ventana con tarjetas (desde T6.6 con la
   cabecera en un degradado que gira; desde T6.7 la barra superior proyecta
   una sombra que respira), un recorte con scroll y un
   diálogo que cambia de opacidad. Cambia el tamaño de la ventana, minimízala,
   ciérrala; al cerrar imprime los tiempos por cuadro. `--immediate` presenta
   sin vsync para ver el coste real.
6. Con Visual Studio, `cmake --build build --target aether_gpu_regenerate_shaders`
   regenera los shaders con el compilador de Windows; `git diff` dice si el DXBC
   cambia respecto al de Wine, y el autotest debe seguir pasando con él.

Lo que interesa saber de vuelta: la salida completa de los pasos 2 a 4, si la
ventana de la demo se ve bien y responde al cambio de tamaño, y los tiempos del
paso 5 con y sin `--immediate`.
