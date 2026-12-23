// Repintado parcial del backend GPU (T6.17, primera parte, y rectángulos de
// daño de T6.2): qué píxeles cambian entre dos listas de dibujo y qué parte de
// la lista hay que volver a dibujar para actualizarlos.
//
// La comparación es la de la CPU (software/damage.h, T2.5 y T5.2): se alinean
// las dos listas y el daño es la unión de las cajas de los elementos sin
// pareja. Un elemento es una figura o un evento de capa; su clave son los datos
// que lee el shader, con los índices a DrawList::data sustituidos por los
// datos a los que apuntan (un registro que solo cambia de sitio no es daño).
// La secuencia de operaciones que tocan un píxel fuera del daño es la misma en los
// dos cuadros, así que su valor también, con la mezcla de la GPU o con la que
// sea: el resultado no es aproximado.
//
// Con una cadena de intercambio, el búfer trasero no guarda el cuadro anterior
// sino el de hace `edad` presentaciones: hay que repintar además el daño de los
// cuadros intermedios. ListDamage guarda ese historial.
//
// No toca ningún API gráfico: el dispositivo y el emulador pintan un Cut.
#ifndef AETHER_RENDERING_GPU_LIST_DAMAGE_H
#define AETHER_RENDERING_GPU_LIST_DAMAGE_H

#include "draw_list.h"
#include "../software/damage.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace aether::rendering::gpu {

using PixelBox = software::damage::Box;  // l, t, r, b en píxeles de la ventana

// Parte de la ventana: entera, o hasta max_boxes cajas sin solapes.
struct PaintRegion {
  bool full{true};
  int count{};
  PixelBox boxes[software::damage::max_boxes]{};
  std::uint64_t pixels{};  // los que cubren las cajas (0 si full)
  bool nothing() const noexcept { return !full && count == 0; }
};

// Lo que hay que dibujar para repintar una región que no es la ventana entera:
// primero se borran a transparente las cajas de `clears` en el destino y luego
// van las órdenes, cada una limitada a su caja de `regions` (tijera). Las
// figuras son copias de las de la lista que tocan cada caja, en su orden, así
// que una que toca dos cajas va dos veces. begin_layer borra solo su caja de
// la capa y end_layer compone solo esa caja. Los datos y los atlas siguen
// siendo los de la DrawList.
struct Cut {
  std::vector<PixelBox> clears;
  std::vector<ShapeInstance> shapes;
  std::vector<Command> commands;
  std::vector<PixelBox> regions;  // una por orden
  void clear() noexcept {
    clears.clear();
    shapes.clear();
    commands.clear();
    regions.clear();
  }
};
void cut(const DrawList& list, const PaintRegion& region, Cut& out);

// Un elemento que lee lo ya pintado debajo de él y a su alrededor (un filtro de
// fondo): su caja y los píxeles que mira más allá de ella. Cambiar uno de los
// píxeles que lee lo cambia a él, y para volver a pintarlo hace falta tener
// debajo lo que había en su momento, no el resultado final: si el daño toca su
// alcance, se repinta el alcance entero, en una sola caja.
struct BackdropReader {
  PixelBox box{};
  int reach{};
};
// Amplía las cajas hasta que ninguna toca a medias el alcance de un lector.
void close_over_readers(const std::vector<BackdropReader>& readers, int width, int height, PaintRegion& region);

class ListDamage {
 public:
  struct Plan {
    PaintRegion changed;  // lo que cambia frente al cuadro que se ve: lo que se presenta
    PaintRegion paint;    // lo que hay que repintar en el búfer trasero
    int unmatched{};      // elementos sin pareja (diagnóstico)
  };
  // Compara la lista con la del último cuadro presentado. buffer_age: hace
  // cuántas presentaciones se pintó lo que guarda el destino (1: el cuadro
  // anterior, como una textura propia; 0: no se sabe, se repinta entero).
  const Plan& next(const DrawList& list, std::uint32_t buffer_age);
  // El plan de next() se pintó y se presentó: su lista es lo que se ve.
  void presented();
  // El plan no cambia nada y no se presentó: la lista es ya la que se ve y los
  // búferes no giran.
  void unchanged();
  // La ventana la pintó otro (la CPU) o no se sabe qué muestra: el siguiente
  // cuadro cambia entero, y los búferes que quedan de antes también.
  void invalidate() noexcept;

 private:
  static constexpr std::uint32_t max_age = 4;
  struct Item {
    std::uint64_t hash{};
    std::uint32_t first{}, count{};  // su clave en Keys::words
    PixelBox box{};
    bool renewed{};  // lee texels del atlas que sube esta misma lista
  };
  struct Keys {
    bool valid{};
    std::uint32_t width{}, height{};
    std::vector<std::uint32_t> words;
    std::vector<Item> items;
    std::vector<BackdropReader> readers;
  };
  void describe(const DrawList& list, Keys& keys);

  Keys shown_, next_;
  Plan plan_;
  PaintRegion history_[max_age - 1];  // daño de los últimos cuadros presentados, el más nuevo primero
  software::damage::Scratch scratch_;
  std::vector<std::uint64_t> uploads_[2];  // sitios que sube la lista: glifos e imágenes
  std::vector<std::size_t> open_;
};

}  // namespace aether::rendering::gpu
#endif
