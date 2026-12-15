#pragma once
#include "../native_frame.h"
#include "../text/glyph_mask_a8.h"
#include <aether/rendering/preparation/paint_snapshot.hpp>
namespace aether::rendering::software {
namespace prep = aether::rendering::preparation;
enum class Status { ok, unsupported, limit_exceeded, cancelled, allocation_failed, frame_failed, numeric_error, missing_mask, invalid_mask };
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
};
// R11: uniform circular rounded fills (central bands + grid16x16), uniform rounded strokes, one active uniform rounded clip plus rectangle clips; DPI=1.
// Owner-thread synchronous call. No reentry or store mutation by callbacks.
// Unsupported commands reject the whole frame before candidate allocation.
// Allocation and all failures preserve the confirmed frame.
Result render(FrameStore&, const prep::PreparedFrame&, prep::Cancellation* = nullptr) noexcept;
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
Result render_general(FrameStore&, const prep::PreparedFrame&,
 std::span<const std::shared_ptr<const text::GlyphMaskA8>>, prep::Cancellation* = nullptr,
 bool reference = false, std::uint64_t frame_identity = 0) noexcept;
}
