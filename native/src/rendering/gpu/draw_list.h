// Lista de dibujo neutral del backend GPU (T6.1).
//
// Es lo único que un dispositivo GPU (Direct3D 11 hoy, Vulkan después) recibe
// por cuadro: figuras ya en píxeles de dispositivo, con su recorte
// rectangular, su color en bytes y la aritmética de la CPU; y órdenes que
// dicen en qué orden dibujarlas y cuándo abrir o cerrar una capa. No tiene
// ningún tipo de un API gráfico, así que se construye y se prueba en Linux.
//
// `ShapeInstance` tiene exactamente la disposición de los atributos por
// instancia del struct `Shape` de shaders/shape.hlsl: once bloques de 16
// bytes, en el mismo orden. El búfer de instancias es este vector tal cual.
//
// Coordenadas: las de la figura son locales a `origin` (esquina entera de la
// caja de píxeles que cubre), calculadas en double y guardadas en float. Así
// un píxel lejos del origen de la ventana no pierde precisión.
#ifndef AETHER_RENDERING_GPU_DRAW_LIST_H
#define AETHER_RENDERING_GPU_DRAW_LIST_H

#include "glyph_atlas.h"
#include "../filters/backdrop_plan.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace aether::rendering::gpu {

struct ShapeInstance {
  float rect[4];            // figura exterior recortada: l, t, r, b, locales a origin
  float original[4];        // figura exterior sin recortar
  float radii_x[4];         // esquinas 0..3: arriba izq., arriba der., abajo der., abajo izq.
  float radii_y[4];
  float inner[4];           // hueco recortado (trazos y bordes lisos); vacío si no hay
  float inner_original[4];
  float inner_radii_x[4];
  float inner_radii_y[4];
  std::uint32_t color[4];   // b, g, r, a en bytes sin premultiplicar, como channels/alpha de la CPU
  std::uint32_t flags[4];   // [0] esquinas exteriores, [1] esquinas del hueco, [2] tipo (ShapeKind), [3] estilos de un borde
  std::int32_t box[4];      // píxeles que se recorren: x0, y0, x1, y1 en la ventana; origin = (x0, y0)
  // T6.9: recortes redondeados activos. [0] primer float de su registro en
  // DrawList::data (no_clip si no hay), [1] número de curvas, [2] y [3]
  // origen entero del registro menos origin (int32 guardado en uint32).
  std::uint32_t clip[4];
};
inline constexpr std::uint32_t no_clip = 0xFFFFFFFFu;
// Registro de recortes redondeados: 4 texels por curva, de la más interior a
// la más exterior: l, t, r, b relativos al origen entero del registro, radio
// uniforme, 1 si tiene radios por esquina (entonces el radio es 0), 2 sin uso,
// radios x de las esquinas 0..3, radios y, 2 sin uso.
inline constexpr std::size_t clip_curve_texels = 4;
// Tipo de figura (flags[2]). Un grupo de bordes (border) reutiliza los campos:
//  rect: caja exterior recortada; original: caja exterior; inner_original:
//  caja interior; inner: grosor de los lados arriba, derecha, abajo e
//  izquierda (calculado en double); radii_x, radii_y: radios de las esquinas
//  exteriores; inner_radii_x, inner_radii_y: los de la caja interior (cero
//  con esquinas rectas); flags[0]: 1 si el grupo tiene radios (la CPU lo
//  trata entonces como figura con esquinas aunque algún radio sea 0);
//  flags[3]: estilo de cada lado (AETHER_BORDER_STYLE_*, 0 si falta) en los
//  bits 8s..8s+7; color[0]: primer texel del registro del grupo en
//  DrawList::data, cuyos 4 primeros texels son el color b, g, r, a en
//  [0, 1] de cada lado, sin cuantizar, como lo suma la CPU.
//
// T6.5: un glifo (glyph) es una máscara A8 del atlas (glyph_atlas.h):
//  rect: píxeles del glifo dentro del recorte rectangular; original: caja
//  entera de la máscara (enteros); inner[0], inner[1]: texel del atlas de su
//  esquina superior izquierda; flags[0]: página del atlas; color: el del
//  texto en bytes. El resto como una figura (clip incluido).
//
// T6.6: un relleno con degradado lineal (gradient) es una figura sin hueco
//  (rect, original, radii_x, radii_y, flags[0] y clip como un relleno) con:
//  inner[0..2]: t en el origen de la figura y su variación por píxel en x e
//  y (t = inner[0] + x * inner[1] + y * inner[2], coordenadas locales);
//  inner[3]: opacidad del comando; color[0]: primer float del registro de
//  paradas en DrawList::data; color[1]: número de paradas; color[2]: 1 si la
//  longitud del degradado no es positiva y finita (la CPU divide entonces por
//  cero: inner[0..2] son el numerador y la dirección, y solo cuenta su signo).
//  Registro: los offsets de las paradas, rellenos hasta múltiplo de 4, y
//  después el color de cada parada premultiplicado (b*a, g*a, r*a, a) en
//  float, como lo interpola la CPU.
// T6.8: una imagen (image) es un tramo de una imagen del atlas de imágenes
//  (BGRA8 premultiplicado), muestreado como la CPU (bilineal en el centro del
//  píxel, sin fundir con el tramo siguiente): rect: píxeles del tramo dentro
//  del recorte rectangular; original: el tramo entero (destino); inner_original:
//  su origen en la imagen (x, y, ancho, alto, en texels de la imagen);
//  inner[0], inner[1]: texel del atlas de la esquina de la imagen;
//  inner[2], inner[3]: ancho y alto de la imagen; inner_radii_x[0]: opacidad
//  (0..1); flags[0]: página del atlas. El resto como un relleno sin radios.
// T6.11: la forma de un filtro de fondo (backdrop) es un relleno sin color; la
//  dibuja su propia orden (CommandKind::backdrop) con sus propios shaders, así
//  que no aparece en los tramos de figuras ni en shader_variant.
enum class ShapeKind : std::uint32_t { shape = 0, border = 1, glyph = 2, gradient = 3, shadow = 4, image = 5, backdrop = 6 };


// Pixel shader de una figura: 0 relleno o trazo, 1 borde, 2 borde con arco
// (discontinuo o punteado con radios), 3 glifo, 4 degradado, 5 sombra; más 6
// si va dentro de un recorte con radio; 12 imagen y 13 imagen dentro de un
// recorte con radio. El dispositivo agrupa por este índice.
inline constexpr int shader_variants = 14;
inline int shader_variant(const ShapeInstance& s) noexcept {
  const auto& f = s.flags;
  if (f[2] == std::uint32_t(ShapeKind::image)) return 12 + (s.clip[0] != no_clip ? 1 : 0);  // T6.8
  const int kind = f[2] == std::uint32_t(ShapeKind::shadow)     ? 5
                   : f[2] == std::uint32_t(ShapeKind::gradient) ? 4
                   : f[2] == std::uint32_t(ShapeKind::glyph)    ? 3
                   : f[2] != std::uint32_t(ShapeKind::border)   ? 0
                   : f[1] != 0u                                 ? 2
                                                                : 1;
  return kind + (s.clip[0] != no_clip ? 6 : 0);
}

static_assert(sizeof(ShapeInstance) == 192, "ShapeInstance debe coincidir con Shape de shape.hlsl");

enum class CommandKind : std::uint8_t {
  shapes,      // dibuja las figuras [first, first + count)
  begin_layer, // abre una capa transparente; lo siguiente se dibuja en ella
  end_layer,   // compone la capa sobre la de debajo con `opacity` (byte, como la CPU)
  backdrop,    // T6.11: filtra el fondo ya pintado: figura `first`, filtro DrawList::backdrops[count]
};

struct Command {
  CommandKind kind{};
  std::uint32_t first{}, count{};
  std::uint32_t opacity{255};
  std::uint32_t source{};  // operación del cuadro resuelto que la originó
};

// T6.11: filtro de fondo de una figura ShapeKind::backdrop. backdrop_passes.h
// lo convierte en pasadas.
struct Backdrop {
  filters::Plan plan;   // como mucho un desenfoque, en el primer grupo
  filters::Box out;     // píxeles de la figura, dentro de la superficie
  filters::Box read;    // píxeles de los que depende (para un repintado parcial)
  bool below_layer{};   // lee lo de debajo de la capa abierta con la capa encima
};

// Ancho en texels de la textura de datos (DrawList::data).
inline constexpr std::uint32_t data_width = 1024;

struct DrawList {
  std::uint32_t width{}, height{};
  std::vector<ShapeInstance> shapes;
  std::vector<Command> commands;
  // Datos por grupo que no caben en la instancia, en texels de 4 float: el
  // dispositivo los sube a una textura de data_width texels por fila y el
  // pixel shader los lee por índice (vkd3d no compila Buffer<> ni
  // StructuredBuffer, una Texture2D sí). Siempre un múltiplo de 4 floats.
  std::vector<float> data;
  std::vector<Backdrop> backdrops;
  std::uint32_t max_layer_depth{};
  // T6.5: rectángulos nuevos del atlas de glifos que el dispositivo tiene que
  // subir antes de dibujar esta lista (en este orden). Con un atlas que dura
  // entre cuadros, las listas se dibujan en el orden en que se codificaron;
  // si una se salta, el dispositivo rechaza las siguientes (AtlasState) y
  // quien llama vacía el atlas (GlyphAtlas::clear).
  std::vector<AtlasUpload> atlas_uploads;
  AtlasState atlas{};  // ver AtlasState: estado del atlas que supone la lista
  // T6.8: lo mismo para el atlas de imágenes (BGRA8, 4 bytes por texel).
  std::vector<AtlasUpload> image_uploads;
  AtlasState images{};
  void clear() noexcept {
    width = height = 0;
    shapes.clear();
    commands.clear();
    data.clear();
    backdrops.clear();
    atlas_uploads.clear();
    atlas = {};
    image_uploads.clear();
    images = {};
    max_layer_depth = 0;
  }
  std::size_t data_texels() const noexcept { return data.size() / 4; }
  // Número de llamadas de dibujo que hará un dispositivo: una por orden de figuras
  // y una por composición de capa. Un filtro de fondo cuenta como una más; sus
  // pasadas intermedias (2 a 12, sobre texturas pequeñas) no se cuentan.
  std::size_t draw_calls() const noexcept {
    std::size_t n = 0;
    for (const auto& c : commands) n += c.kind == CommandKind::shapes || c.kind == CommandKind::end_layer || c.kind == CommandKind::backdrop;
    return n;
  }
};

} // namespace aether::rendering::gpu
#endif
