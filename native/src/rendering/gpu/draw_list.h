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
};
// Tipo de figura (flags[2]). Un grupo de bordes (border) reutiliza los campos:
//  rect: caja exterior recortada; original: caja exterior; inner_original:
//  caja interior; inner: grosor de los lados arriba, derecha, abajo e
//  izquierda (calculado en double); radii_x, radii_y, inner_radii_x e
//  inner_radii_y: color b, g, r, a en [0, 1] de cada lado en ese orden, sin
//  cuantizar, como lo suma la CPU; flags[3]: estilo de cada lado
//  (AETHER_BORDER_STYLE_*, 0 si falta) en los bits 8s..8s+7. color no se usa.
enum class ShapeKind : std::uint32_t { shape = 0, border = 1 };

static_assert(sizeof(ShapeInstance) == 176, "ShapeInstance debe coincidir con Shape de shape.hlsl");

enum class CommandKind : std::uint8_t {
  shapes,      // dibuja las figuras [first, first + count)
  begin_layer, // abre una capa transparente; lo siguiente se dibuja en ella
  end_layer,   // compone la capa sobre la de debajo con `opacity` (byte, como la CPU)
};

struct Command {
  CommandKind kind{};
  std::uint32_t first{}, count{};
  std::uint32_t opacity{255};
  std::uint32_t source{};  // operación del cuadro resuelto que la originó
};

struct DrawList {
  std::uint32_t width{}, height{};
  std::vector<ShapeInstance> shapes;
  std::vector<Command> commands;
  std::uint32_t max_layer_depth{};
  void clear() noexcept { width = height = 0; shapes.clear(); commands.clear(); max_layer_depth = 0; }
  // Número de llamadas de dibujo que hará un dispositivo: una por orden de figuras
  // y una por composición de capa.
  std::size_t draw_calls() const noexcept {
    std::size_t n = 0;
    for (const auto& c : commands) n += c.kind == CommandKind::shapes || c.kind == CommandKind::end_layer;
    return n;
  }
};

} // namespace aether::rendering::gpu
#endif
