// Codificador del backend GPU (T6.1): cuadro resuelto -> lista de dibujo.
//
// Recorre resolved::Frame en orden y produce gpu::DrawList: una figura por
// relleno o trazo, ya trasladada a píxeles de dispositivo y recortada por su
// cadena de recortes, con las mismas reglas de admisión que la CPU
// (software/render_kernel.h, plan_events) para lo que comparten. No toca
// ningún API gráfico, así que se prueba en Linux contra la CPU a través del
// emulador (emulator.h).
//
// Lo que la GPU todavía no pinta se rechaza con el motivo de
// resolved::Refusal y el índice de la operación; las capacidades efectivas son
// la intersección de gpu_capabilities con las que pase quien llama.
#ifndef AETHER_RENDERING_GPU_ENCODER_H
#define AETHER_RENDERING_GPU_ENCODER_H

#include "draw_list.h"
#include "glyph_atlas.h"
#include "gpu_capabilities.h"
#include "../resolved/resolved_frame.h"
#include "../text/glyph_mask_a8.h"
#include <aether/rendering/preparation/paint_snapshot.hpp>
#include <cstdint>
#include <memory>
#include <span>

namespace aether::rendering::gpu {

enum class EncodeStatus : std::uint8_t {
  ok,
  invalid,         // el cuadro no pasa resolved::validate
  unsupported,     // rechazo con motivo (refused)
  limit_exceeded,  // más capas anidadas o más figuras de las que admite el backend
                   // (o glifos de un cuadro que no caben en el atlas)
  missing_mask,    // T6.5: un glifo sin su máscara A8 (como la CPU)
  invalid_mask,    // T6.5: máscara nula o repetida en la lista (como la CPU)
};

struct EncodeResult {
  EncodeStatus status{EncodeStatus::ok};
  resolved::Refusal refused{resolved::Refusal::none};
  std::uint32_t operation{};  // operación que falló
  std::uint32_t source{};     // su comando de entrada (Operation::source)
};

// Límites propios. Las capas: como la CPU (8 anidadas). Las figuras: el
// tamaño del búfer de instancias se acota para que un cuadro no pida memoria
// de vídeo sin medida.
inline constexpr std::uint32_t max_layer_depth = 8;
inline constexpr std::size_t max_shapes = 1u << 20;
// Texels de DrawList::data: 16384 filas de data_width, el alto máximo de una
// textura de Direct3D 11.
// Texeles de la geometría de rounded_dash de un grupo (coverage.hlsli):
// 4 esquinas de 76 floats y 4 lados de 6, 328 floats.
inline constexpr std::size_t dash_record_texels = 82;
// T6.4, quinto paso: registro de rounded_dot, 16 texels de lados y los centros
// de las esquinas, dos por texel.
inline constexpr std::size_t dot_record_texels(std::size_t centers) { return 16 + (centers + 1) / 2; }
inline constexpr std::size_t max_data_texels = std::size_t(16384) * 1024;

// T6.5: máscaras A8 del cuadro (las mismas que recibe la CPU en
// render_general) y el atlas donde viven. Con `atlas` nulo se usa uno nuevo
// en cada llamada y la lista sube todas las máscaras que usa; con un atlas
// que dura entre cuadros solo se sube lo nuevo (DrawList::atlas_uploads).
// T6.8: los píxeles de cada imagen del cuadro, en el orden de
// resolved::Frame::images (los da resolved::Bindings), y su atlas. Sin
// `images` las imágenes se rechazan (Refusal::resource); con `image_atlas`
// nulo se usa uno nuevo en cada llamada, como con las máscaras.
struct GlyphInputs {
  std::span<const std::shared_ptr<const text::GlyphMaskA8>> masks;
  GlyphAtlas* atlas{};
  std::span<const std::shared_ptr<const preparation::DecodedImage>> images{};
  ImageAtlas* image_atlas{};
};

// `list` se vacía y se rellena; en caso de error queda vacía. Sin máscaras,
// el texto se rechaza (Refusal::resource), como la CPU.
EncodeResult encode(const resolved::Frame& frame, DrawList& list,
                    const resolved::BackendCapabilities& caps = gpu_capabilities);
EncodeResult encode(const resolved::Frame& frame, DrawList& list, const GlyphInputs& glyphs,
                    const resolved::BackendCapabilities& caps = gpu_capabilities);

}  // namespace aether::rendering::gpu
#endif
