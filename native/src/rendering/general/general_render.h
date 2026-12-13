#pragma once
// Ruta general del render propio: lista publica del motor -> snapshot
// -> resolucion de texto con el host propio -> preparacion -> rasterizador.
#include "text_host.h"
#include "../native_frame.h"
#include "../software/software_renderer.h"
#include <aether/rendering/preparation/paint_snapshot.hpp>
#include <optional>

namespace aether::rendering::general {
inline constexpr std::uint32_t lenient_flag = 1u;
inline constexpr std::uint32_t reference_flag = 2u;
struct Report {
 std::uint32_t commands{}, text_commands{}, glyphs{}, missing_glyphs{}, degraded{}, dropped{}, retries{};
 std::int32_t first_issue_index{-1}, first_issue_tag{-1};
};
struct Outcome {
 std::optional<preparation::Error> preparation; // fallo antes del rasterizador
 software::Result render{};                     // valido si !preparation
};
// Hilo propietario del FrameStore y del TextHost. No lanza. Cualquier fallo
// conserva el frame confirmado.
// device_scale: pixeles fisicos por px CSS de la superficie (aether_surface_create_scaled).
Outcome render_display_list(FrameStore&,aether_display_list_t,TextHost*,std::uint32_t flags,float device_scale,Report&) noexcept;
}
