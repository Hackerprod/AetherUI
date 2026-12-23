#pragma once
#include "truetype_outline.h"
#include "glyph_mask_a8.h"
namespace aether::rendering::text::truetype {
inline constexpr std::uint32_t q1_unhinted=1;
// Cursiva sintetica (T3.6): bit que se suma a q1_unhinted cuando la familia no
// trae cara cursiva ni oblicua. Inclina el contorno x' = x + y*tan(14 grados),
// en unidades de diseno con Y hacia arriba, antes de escalar. Es el angulo por
// defecto de CSS (oblique 14deg) y el mismo sesgo de 1/4 que usa Skia. La
// transformacion es afin, asi que las cuadraticas siguen siendo exactas.
inline constexpr std::uint32_t q1_synthetic_oblique=0x100;
inline constexpr double synthetic_oblique_skew=0.24932800284318069; // tan(14 grados)
// Negrita sintetica (T3.6): bit que pide al host de texto de la ruta general
// engrosar la mascara despues de rasterizar. El nucleo no lo lee: rasteriza el
// contorno igual y la mascara lleva el bit para que su clave de cache sea otra.
inline constexpr std::uint32_t q1_synthetic_bold=0x200;
inline constexpr bool admitted_raster_flags(std::uint32_t f) noexcept {return (f&~(q1_synthetic_oblique|q1_synthetic_bold))==q1_unhinted;}
inline constexpr std::uint64_t max_raster_work=50000000;
inline constexpr std::int32_t max_raster_size_26_6=8192; // 128 px
// Letras grandes: `rasterize` reserva el peor caso (cada submuestra cruza todas
// las aristas) y no pasa de 128 px, asi que rechaza letras que cuestan poco.
// `rasterize_window` rasteriza solo una ventana del glifo, en pixeles enteros
// respecto a su origen (y hacia abajo), con la reserva ajustada a las aristas
// que cruzan la ventana. Da los mismos bytes que esa parte de la mascara entera.
inline constexpr std::int32_t max_window_size_26_6=4096*64;
inline constexpr std::uint64_t max_window_work=4000000000;
inline constexpr std::int64_t max_window_width=8192,max_window_height=512;
struct RasterWindow { std::int32_t left{},top{},right{},bottom{}; };
enum class RasterError { invalid_input, unsupported, numeric_failure, budget_exceeded, out_of_memory, cancelled };
// split_segments counts retained nonhorizontal pieces (the scan cost S).
// generated_pieces includes horizontal pieces and is independently capped.
struct RasterWork {
 // Document-only reservation diagnostics; zero on unchanged legacy entrypoints.
 std::uint64_t edge_scan_pairs{},active_pairs{},prepass_work{},prepass_reserved{},main_reserved{};
 std::uint64_t transformed_segments{},generated_pieces{},split_segments{},edge_checks{},root_steps{},sort_comparisons{},sort_swaps{},sweep_operations{},sample_tests{},output_operations{},reserved{},aggregate_charged{},mask_charged{},units{},cancel_checks{};
};
// Non-refundable reservation, including a later allocation failure/cancellation.
// Single caller thread; not a process CPU budget or shared concurrent counter.
struct AggregateBudget { std::uint64_t remaining{}; };
struct RasterOutput { std::shared_ptr<const GlyphMaskA8> mask; double advance_px{}; std::int32_t advance_26_6{}; };
using RasterResult=std::variant<RasterOutput,RasterError>;
// Unhinted design-unit outlines only. No HTML/provider/shaping registration.
RasterResult rasterize(std::shared_ptr<const Outline>,std::shared_ptr<const FontInstance>,
 unsigned phase_x,unsigned phase_y,Cancellation* =nullptr,RasterWork* =nullptr,AggregateBudget* =nullptr) noexcept;
// Caja del glifo en pixeles enteros (la de la mascara entera); vacia si no
// tiene tinta o si su geometria no es finita.
RasterWindow raster_box(const Outline&,const FontInstance&,unsigned phase_x,unsigned phase_y) noexcept;
RasterResult rasterize_window(std::shared_ptr<const Outline>,std::shared_ptr<const FontInstance>,
 unsigned phase_x,unsigned phase_y,RasterWindow) noexcept;
// Masks charged before A8 allocation, even if subsequently deduplicated.
// Document-only tighter reservation. Pixel algorithm and legacy reservations unchanged.
RasterResult rasterize_document_budgeted(std::shared_ptr<const Outline>,std::shared_ptr<const FontInstance>,unsigned phase_x,unsigned phase_y,AggregateBudget& raster,AggregateBudget& mask_bytes,Cancellation* =nullptr,RasterWork* =nullptr) noexcept;
RasterResult rasterize_budgeted(std::shared_ptr<const Outline>,std::shared_ptr<const FontInstance>,
 unsigned phase_x,unsigned phase_y,AggregateBudget& raster,AggregateBudget& mask_bytes,Cancellation* =nullptr,RasterWork* =nullptr) noexcept;
}
