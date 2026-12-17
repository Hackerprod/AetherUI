# Render propio: backend GPU con Direct3D 11 (Fase 6)

Estado: T6.1 a T6.4 en marcha (T6.4: rellenos, trazos y bordes con esquinas
rectas; faltan bordes con radios). Probado en Linux (pruebas sin GPU) y bajo Wine
(Direct3D 11 de Wine sobre llvmpipe). **Nada de esto está probado todavía en
Windows real**; la sección "Probar en Windows" dice cómo hacerlo.

## Qué hay

```
native/src/rendering/gpu/
  gpu_capabilities.h       capacidades que publica el backend (resolved::BackendCapabilities)
  draw_list.h              lista de dibujo: figuras por instancia y comandos (tramos, capas)
  encoder.h/.cpp           cuadro resuelto -> lista de dibujo; mismas reglas y rechazos que la CPU
  emulator.h/.cpp          ejecuta en C++ la misma fuente que el pixel shader (solo pruebas)
  rhi/device.h             interfaz de dispositivo, destinos y presentación, sin tipos de D3D
  d3d11/d3d11_device.*     implementación Direct3D 11 (único sitio con tipos de D3D11 y DXGI)
  shaders/coverage.hlsli   matemática de cobertura y mezcla, compartida HLSL y C++
  shaders/hlsl_compat.h    lo mínimo de HLSL en C++ para compilar coverage.hlsli
  shaders/shape.hlsl       figuras: VS de tira de 4 vértices por instancia, PS de rellenos y de bordes
  shaders/border_arc.hlsl  PS de bordes con radios y lados discontinuos o punteados (AE_ARC_MODE 1)
  shaders/composite.hlsl   composición de capas con opacidad
  shaders/compiled/*.h     DXBC embebido (generado, va en el repositorio)
  hlslc/hlslc.cpp          compilador de shaders sobre d3dcompiler_47
  gpu.cmake                objetivos y pruebas
native/tests/
  test_gpu_encoder.cpp         Linux: codificador + emulación frente a la CPU
  test_gpu_shader_sources.cpp  Linux: el DXBC corresponde a las fuentes actuales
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

**Presentación (T6.2).** `CreateSwapChainForHwnd` con `FLIP_DISCARD`, si no
`FLIP_SEQUENTIAL` (Windows 8), si no el modelo clásico `DISCARD`; BGRA8, dos
búferes, vsync configurable (`PresentMode`), `ResizeBuffers` al cambiar de
tamaño, `DXGI_STATUS_OCCLUDED` cuenta como bien, y los errores de dispositivo
quitado o reiniciado se informan como `device_lost`. Sin lectura de vuelta ni
subida de píxeles: por cuadro solo sube el búfer de instancias. Pendiente de
T6.2: rectángulos de daño (`Present1` con `DXGI_PRESENT_PARAMETERS`), que
necesitan regiones dañadas del render propio (T2.5, T6.17).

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
bordes y capas dentro); traslaciones y scroll; capas de opacidad;
densidades 1, 1,25, 1,5 y 2.

Rechaza con el mismo motivo y el mismo índice de comando que la CPU estrechada
a estas capacidades: transformaciones que no son traslaciones, radios de
figuras o recortes que no caben, trazos degenerados, bordes cuyos radios no caben o cuyas esquinas
punteadas se pisan (`border_radii`), discontinuos y punteados con radios fuera de límites, bordes sin hueco, densidad
1,75, más de 8 capas anidadas. Lo que la CPU pinta y la GPU todavía no
(sombras, degradados, texto, imágenes) sale como rechazo `command` en su
índice: quien llama puede caer a la CPU.

## Medidas

Linux, GCC 13, `-O2 -ffp-contract=off`:

- `aether.gpu-encoder`: 244 escenas de 160×120 (34 fijas, 15 de ellas de
  bordes, 8 con radios, 2 discontinuas y 2 punteadas, y 5 de recortes con
  radio; 60 aleatorias de figuras, 30 de bordes rectos, 30 de bordes con
  radios, 30 de bordes discontinuos con radios, 30 de punteados con radios y
  30 de hasta tres recortes con radio anidados con rellenos, trazos y bordes
  dentro, con semilla fija). Emulación del shader frente a la CPU: 257 de
  4.684.800 píxeles con alguna diferencia, máximo 1/255. Más los rechazos con el motivo e índice de la CPU
  (punteado con radios demasiado fino, radios que no caben y recortes con radios que no caben incluidos), los comandos que la GPU aún no pinta y el límite de 8 capas.
- `aether.gpu-shader-sources`: hashes y cabeceras DXBC de los nueve shaders.

Wine 9.0 con wined3d sobre llvmpipe (Direct3D 11 de nivel 11_1 implementado
sobre OpenGL en CPU), en una máquina virtual sin GPU:

- `gpu_d3d11_selftest`: las 244 escenas pasan; frente a la CPU, 5.225 de
  4.684.800 píxeles distintos, máximo 1/255; frente a la emulación, 4.968,
  máximo 1/255. 20.000 figuras en 1024×768 iguales a la emulación salvo 1/255.
  Cadena de intercambio flip-discard, 30 presentaciones con y sin vsync, cambio
  de tamaño. `--warp` y `--debug` no prueban nada bajo Wine (no hay WARP ni
  capa de depuración real).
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
   Imprime el adaptador, cuántos píxeles difieren de la CPU y el máximo, el
   tiempo de 20.000 figuras y el modelo de presentación. Si algo falla,
   `gpu_d3d11_selftest.exe --dump fallos` guarda en `fallos\` las imágenes de la
   CPU y de Direct3D de cada escena que no pasa.
3. `gpu_d3d11_selftest.exe --warp` para el rasterizador por software de Windows.
4. `gpu_d3d11_selftest.exe --debug` para la capa de depuración. Necesita las
   "Herramientas de gráficos" de Windows (Configuración, Aplicaciones,
   Características opcionales). Debe terminar en `OK` sin líneas
   "capa de depuracion:".
5. `gpu_d3d11_demo.exe`: una ventana con tarjetas, un recorte con scroll y un
   diálogo que cambia de opacidad. Cambia el tamaño de la ventana, minimízala,
   ciérrala; al cerrar imprime los tiempos por cuadro. `--immediate` presenta
   sin vsync para ver el coste real.
6. Con Visual Studio, `cmake --build build --target aether_gpu_regenerate_shaders`
   regenera los shaders con el compilador de Windows; `git diff` dice si el DXBC
   cambia respecto al de Wine, y el autotest debe seguir pasando con él.

Lo que interesa saber de vuelta: la salida completa de los pasos 2 a 4, si la
ventana de la demo se ve bien y responde al cambio de tamaño, y los tiempos del
paso 5 con y sin `--immediate`.
