#pragma once
// Ruta general del render propio: lista publica del motor -> snapshot
// -> resolucion de texto con el host propio -> preparacion -> rasterizador.
#include "text_host.h"
#include "../native_frame.h"
#include "../software/software_renderer.h"
#include <aether/rendering/preparation/paint_snapshot.hpp>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace aether::rendering::html_ltr { class ImageRegistry; }
namespace aether::rendering::general {
// Solo diagnostico: aproxima u omite lo que no sabe pintar y lo enumera en el
// informe. Nunca es un modo de produccion.
inline constexpr std::uint32_t diagnostic_flag = 1u;
// Interna (T6.10): repite el cuadro con el remuestreo afin de la CPU, despues de
// que el receptor no pintara las capas afines sin remuestrear.
inline constexpr std::uint32_t cpu_affine_flag = 1u << 30;
inline constexpr std::uint32_t reference_flag = 2u;
// Motivo estable de un rechazo (estricto) o de una aproximacion u omision
// (diagnostico). Los valores son ABI: coinciden con aether_surface_render_reason_t.
enum class Reason : std::uint32_t {
 none=0, other=1, invalid_payload=2, limit=3, geometry_range=4,
 text_not_resolved=10, text_invalid_utf8=11, text_gradient=12, text_shadow_blur=13, text_decoration=14,
 nonuniform_radii=20, border_rounded=21, border_style=22, stroke_degenerate=23, rounded_clip=24,
 box_shadow_inset=30, box_shadow_rounded=31, box_shadow_range=32,
 gradient_stops=40, transform=50,
 background_image=60, backdrop_filter=61, scrollbar_chrome=62
};
enum class Action : std::uint32_t { rejected=1, approximated=2, omitted=3 };
struct Issue { std::int32_t index{-1}, tag{-1}; Reason reason{Reason::none}; Action action{Action::rejected}; };
inline constexpr std::size_t max_reported_issues = 4096;
struct Report {
 std::uint32_t commands{}, text_commands{}, glyphs{}, missing_glyphs{}, degraded{}, dropped{}, retries{};
 std::int32_t first_issue_index{-1}, first_issue_tag{-1};
 Reason first_issue_reason{Reason::none};
 std::uint32_t issue_count{};      // total; issues guarda como mucho max_reported_issues
 std::uint64_t raster_work{};      // unidades cobradas al presupuesto del nucleo en la ultima pasada
 bool reused_preparation{};        // T2.2: lista igual a la del cuadro anterior, no se volvio a preparar
 std::vector<Issue> issues;
};
struct Outcome {
 std::optional<preparation::Error> preparation; // fallo antes del rasterizador
 software::Result render{};                     // valido si !preparation
};
// T6.16: un backend que puede pintar el cuadro ya preparado antes que el
// rasterizador de la CPU (la superficie con GPU). paint devuelve true si lo
// pintó; con false sigue la CPU sobre el FrameStore, como sin él. La caché de
// cuadros preparados también le sirve: un cuadro igual al anterior se le pasa
// sin volver a prepararlo.
struct PreparedSink {
 virtual bool paint(const preparation::PreparedFrame& frame,std::span<const std::shared_ptr<const text::GlyphMaskA8>> masks) noexcept = 0;
 // Con un cuadro igual al anterior (acierto de la cache de preparados): true
 // si el receptor ya muestra ese cuadro, pintado por el, y no hace falta
 // volver a pintarlo. Se pregunta antes de paint.
 virtual bool still_showing() noexcept {return false;}
 // T6.10: el lado mas largo de una capa afin que el receptor remuestrea el
 // mismo (preparation::Image::affine), 0 si no lo hace. Si luego no pinta el
 // cuadro, se repite con el remuestreo de la CPU.
 virtual int affine_layer_limit() const noexcept {return 0;}
protected:
 ~PreparedSink() = default;
};
// Hilo propietario del FrameStore y del TextHost. No lanza. Cualquier fallo
// conserva el frame confirmado.
// device_scale: pixeles fisicos por px CSS de la superficie (aether_surface_create_scaled).
// images (T4.6): pixeles ya decodificados por fuente para DRAW_BACKGROUND_IMAGE
// con geometria resuelta. Sin registro, o sin la fuente en el, la imagen se
// rechaza con motivo (background_image) como antes.
Outcome render_display_list(FrameStore&,aether_display_list_t,TextHost*,std::uint32_t flags,float device_scale,Report&,
 const html_ltr::ImageRegistry* images=nullptr,PreparedSink* sink=nullptr) noexcept;
// Para pruebas: veces que un ambito afin (T4.1) se tomo ya remuestreado del
// cuadro anterior en esta superficie.
std::uint64_t affine_cache_hits(FrameStore&) noexcept;
// Para pruebas: veces que una sombra de texto con desenfoque o un texto con
// degradado (T4.8, T4.5) salio de la cache de esta superficie, y cuantos se
// calcularon y se guardaron en ella.
struct TextEffectCounts { std::uint64_t hits{}, stores{}; };
TextEffectCounts text_effect_counts(FrameStore&) noexcept;
}
