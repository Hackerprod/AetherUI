#pragma once
#include "../native_frame.h"
#include "../resolved/backend_capabilities.h"
#include "../text/glyph_mask_a8.h"
#include <aether/rendering/preparation/paint_snapshot.hpp>
namespace aether::rendering::software {
namespace prep = aether::rendering::preparation;
enum class Status { ok, unsupported, limit_exceeded, cancelled, allocation_failed, frame_failed, numeric_error, missing_mask, invalid_mask };
// T1.3: coste neutral de un cuadro. El planificador cuenta, por tipo de
// operacion, cuantas unidades necesita (pixeles, muestras de esquina, lineas
// de sombra); cada backend convierte esas cuentas a su presupuesto. La CPU lo
// hace con cpu_cost_factor (render_kernel.h) y el tope max_work.
enum class CostKind : unsigned {
 target_pixels, layer_pixels, fill_pixels, rounded_fill_pixels, stroke_pixels, rounded_stroke_pixels,
 corner_samples, gradient_pixels, gradient_edge_pixels, border_pixels, border_edge_pixels,
 shadow_lines, shadow_pixels, glyph_pixels, filtered_glyph_pixels, image_pixels, clip_pixels, clip_corner_samples,
 shadow_corner_evaluations, shadow_corner_terms,
 dash_arc_pixels, // T4.2: pixeles donde un lado discontinuo mide su posicion en arco de esquina
 dash_band_pixels, // T4.2: interior de banda de un lado discontinuo en su tramo recto (16 evaluaciones); T4.4: tambien de un lado doble, groove, ridge, inset u outset (16 tonos)
 shadow_clip_lines, // T4.7: columnas y filas de una sombra bajo recorte redondeado (32 integrales cada una)
 shadow_clip_pixels, // T4.7: pixeles de sombra no centrales al recorte redondeado (256 celdas)
 shadow_clip_tests, // T4.7: pixel de sombra en una caja de esquina de una curva del recorte (sus cuatro vertices)
 dot_centers, // T4.4: centro de un punto colocado en una esquina redondeada (biseccion sobre el arco) o esquina media tabulada
 dash_cut_evaluations, // T4.2: evaluaciones del arco al preparar los cortes de trazo de un discontinuo con radios
 dash_cut_pixels, // T4.2: pixeles de esquina de un discontinuo con radios resueltos con los cortes de trazo (256 busquedas)
 backdrop_pixels, // T4.9: pixeles que lee un filtro de fondo
 count
};
struct FrameCost {
 std::uint64_t counts[unsigned(CostKind::count)]{};
 CostKind exceeded{CostKind::count}; // tipo que agoto el presupuesto, o count
 std::uint64_t limit{}; // tope de trabajo de la CPU para este cuadro (crece con el objetivo, T1.3)
 std::uint64_t operator[](CostKind k) const noexcept {return counts[unsigned(k)];}
};
struct Result {
 Status status{Status::ok};
 FrameStatus frame_status{FrameStatus::ok};
 std::size_t command_index{};
 std::uint64_t pixel_budget{}; // Includes transparent clear. Not a time metric.
 std::uint64_t corner_pixel_bound{}; // Sum across rounded draws, on success.
 std::uint64_t sampled_pixels{}; // Each incurs 256 membership tests, on success.
 std::uint64_t inner_corner_pixel_bound{}; // Rounded stroke inner shapes, separate.
 std::uint64_t inner_sampled_pixels{};
 std::uint64_t clip_corner_pixel_bound{};
 std::uint64_t joint_sampled_pixels{};
 std::uint64_t mask_count{}, mask_bytes{}, glyph_uses{}, mask_pixel_visits{};
 std::uint64_t preparation_ns{}, composition_ns{}; // measured only for successful render
 std::uint64_t image_uses{}, image_bytes{}; // image tiles painted; unique decoded bytes
 bool plan_reused{}; // T2.2: el plan de dibujo salio del cuadro anterior (misma identidad)
 bool paint_repeated{}; // T2.5: cuadro igual al confirmado; se copiaron sus pixeles sin pintar
 // T2.5 y T5.2, dano parcial: se repintaron damage_boxes rectangulos (damage_pixels
 // pixeles) dentro de la caja [damage_left, damage_right) x [damage_top,
 // damage_bottom); el resto se copio del cuadro confirmado. partial_paint falso:
 // se pinto el cuadro entero. damage_verified: el modo de verificacion repinto el
 // cuadro entero y lo comparo; damage_mismatch: difirio y se publico el entero.
 bool partial_paint{};
 int damage_left{},damage_top{},damage_right{},damage_bottom{};
 int damage_boxes{};
 std::uint64_t damage_pixels{};
 bool damage_verified{},damage_mismatch{};
 // damage_aged: el candidato traia el cuadro anterior al confirmado y se repinto
 // la union de los dos danos sin copiar el confirmado (edad del bufer).
 bool damage_aged{};
 // T5.4, scroll por composicion: un bloque de la lista se desplazo (scroll_dx,
 // scroll_dy) pixeles enteros; scroll_copy_pixels pixeles se copiaron del cuadro
 // confirmado con ese desplazamiento y solo se repintaron las cajas de dano.
 bool scroll_composed{};
 int scroll_dx{},scroll_dy{};
 std::uint64_t scroll_copy_pixels{};
 FrameCost cost{}; // T1.3: coste neutral cobrado hasta el final o hasta el rechazo
 resolved::Refusal refused{}; // T1.2 paso 4: capacidad que falto cuando status es unsupported
};
// R11: uniform circular rounded fills (central bands + grid16x16), uniform rounded strokes, one active uniform rounded clip plus rectangle clips; DPI=1.
// Owner-thread synchronous call. No reentry or store mutation by callbacks.
// Unsupported commands reject the whole frame before candidate allocation.
// Allocation and all failures preserve the confirmed frame.
Result render(FrameStore&, const prep::PreparedFrame&, prep::Cancellation* = nullptr) noexcept;
// T1.2 paso 4: lo que este rasterizador sabe pintar, y la misma entrada con
// capacidades mas estrechas (por ejemplo, las comunes a dos backends). Nunca
// se amplian: el nucleo usa la interseccion con las de la CPU.
resolved::BackendCapabilities capabilities() noexcept;
Result render(FrameStore&, const prep::PreparedFrame&, const resolved::BackendCapabilities&, prep::Cancellation* = nullptr) noexcept;
// Explicit synthetic/precomputed A8 input only. Ordinary render still rejects text.
// No provider registration, HTML gate, or public ABI change.
Result render_a8(FrameStore&, const prep::PreparedFrame&,
 std::span<const std::shared_ptr<const text::GlyphMaskA8>>, prep::Cancellation* = nullptr) noexcept;
// Ruta general de display list. Mismo kernel y mismo contrato de frame
// que render_a8, con la capacidad opt-in GeneralTextStorage: el texto fuera de
// la rejilla 1/64 se ajusta a ella y el texto bajo un recorte redondeado se pinta
// multiplicado por la cobertura del recorte. render() y render_a8() no cambian.
// reference=true pinta pixel a pixel con el cuerpo de referencia, sin tramos:
// es el oraculo contra el que se comprueba, byte a byte, el rasterizado rapido.
// frame_identity distinto de 0 dice que este cuadro preparado y estas mascaras
// son exactamente los de la ultima llamada con el mismo valor en este
// FrameStore (mismo objeto, sin cambios): entonces el plan de dibujo de esa
// llamada vale si el objetivo tiene el mismo tamano y escala (T2.2).
// previous_identity distinto de 0 dice que el cuadro preparado de la llamada con
// esa identidad sigue vivo y sin cambios durante esta llamada: el nucleo puede
// comparar su plan con el nuevo y repintar solo las filas que cambian (T2.5).
Result render_general(FrameStore&, const prep::PreparedFrame&,
 std::span<const std::shared_ptr<const text::GlyphMaskA8>>, prep::Cancellation* = nullptr,
 bool reference = false, std::uint64_t frame_identity = 0, std::uint64_t previous_identity = 0) noexcept;
}
