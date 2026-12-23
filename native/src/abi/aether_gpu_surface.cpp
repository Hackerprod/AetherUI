// Superficie con GPU del render propio (T6.16). Ver aether/aether_gpu_surface.h.
//
// Cada cuadro sigue la ruta general (rendering/general) hasta el cuadro
// preparado; ahí el receptor (PreparedSink) lo resuelve, lo codifica para la
// GPU y lo pinta y presenta. Si el codificador lo rechaza o el dispositivo
// falla, la ruta general sigue y lo pinta la CPU en el FrameStore propio, y
// sus píxeles se suben a la ventana. Con AETHER_HAS_GPU_D3D11 = 0 (Linux, o
// Windows sin el backend) la superficie no se crea.
//
// T6.17: cada cuadro se compara con el que se ve (gpu/list_damage.h) y solo se
// repintan y se presentan las cajas que cambian. Lo que la ventana no sabe de
// antes se repinta entero: los primeros cuadros, tras cambiar de tamaño, tras
// perder el dispositivo y tras un cuadro de la CPU. Dos variables de entorno,
// que se leen al crear la superficie, para medir y para comprobar:
//  AETHER_GPU_FULL_REPAINT=1  repinta y presenta siempre la ventana entera.
//  AETHER_DAMAGE_VERIFY=1     (la misma que en la CPU) tras cada repintado
//                             parcial lee la imagen, repinta el cuadro entero
//                             aparte y compara; si no son iguales lo avisa por
//                             stderr y ese cuadro lo pinta la CPU, con el
//                             motivo AETHER_GPU_REFUSAL_DEVICE.
#include <aether/aether.h>
#include <aether/aether_gpu_surface.h>
#include "../rendering/native_frame.h"
#include "../rendering/general/general_render.h"
#include "../rendering/general/image_store_handle.h"
#include "../rendering/general/text_host_handle.h"
#ifdef AETHER_HAS_GPU_D3D11
#include "../rendering/gpu/d3d11/d3d11_device.h"
#include "../rendering/gpu/encoder.h"
#include "../rendering/gpu/glyph_atlas.h"
#include "../rendering/gpu/list_damage.h"
#include "../rendering/resolved/resolve.h"
#endif
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>
#include <optional>
#include <vector>

namespace r = aether::rendering;
namespace gen = aether::rendering::general;

#ifdef AETHER_HAS_GPU_D3D11
namespace g = aether::rendering::gpu;
#endif

struct aether_gpu_surface_s {
    r::FrameStore store;  // viewport y cuadros de la CPU
    std::uint32_t flags{};
    std::uint64_t gpu_frames{}, cpu_frames{};
#ifdef AETHER_HAS_GPU_D3D11
    void* window{};
    std::unique_ptr<g::Device> device;
    std::unique_ptr<g::SwapchainTarget> chain;
    g::GlyphAtlas atlas;
    g::ImageAtlas images;
    g::DrawList list;
    g::ListDamage damage;
    g::Cut cut;
    bool full_repaint{}, verify{};
    std::uint32_t chain_width{}, chain_height{};
    // El último cuadro presentado lo pintó la GPU en esta cadena: uno igual
    // (acierto de la caché de preparados) no se vuelve a pintar ni presentar.
    bool showing_gpu_frame{};
#endif
};

namespace {
aether_status_t frame_status(r::FrameStatus s) noexcept {
    switch (s) {
    case r::FrameStatus::ok: return AETHER_OK;
    case r::FrameStatus::invalid_viewport: return AETHER_ERROR_INVALID_ARGUMENT;
    case r::FrameStatus::suspended: return AETHER_ERROR_SUSPENDED;
    case r::FrameStatus::allocation_failed: return AETHER_ERROR_OUT_OF_MEMORY;
    case r::FrameStatus::wrong_thread: return AETHER_ERROR_WRONG_THREAD;
    case r::FrameStatus::exhausted: return AETHER_ERROR_EXHAUSTED;
    default: return AETHER_ERROR_INTERNAL;
    }
}
// Mismo reparto que aether_surface.cpp para los fallos de la ruta general.
aether_status_t preparation_status(r::preparation::ErrorCode c) noexcept {
    using E = r::preparation::ErrorCode;
    switch (c) {
    case E::OUT_OF_MEMORY: return AETHER_ERROR_OUT_OF_MEMORY;
    case E::COMMAND_COUNT: case E::LIMIT_EXCEEDED: return AETHER_ERROR_LIMIT_EXCEEDED;
    case E::UNKNOWN_TAG: case E::UNSUPPORTED_TAG: case E::UnsupportedValidationDomain: return AETHER_ERROR_UNSUPPORTED;
    case E::INVALID_LIST: case E::INVALID_PAYLOAD: case E::INVALID_UTF8:
    case E::STACK_UNDERFLOW: case E::STACK_MISMATCH: case E::CLIP_TRANSFORM_CROSSING:
    case E::UNCLOSED_SCOPE: case E::NUMERIC_RANGE: return AETHER_ERROR_INVALID_ARGUMENT;
    default: return AETHER_ERROR_INTERNAL;
    }
}
aether_status_t rendering_status(r::software::Result v) noexcept {
    using S = r::software::Status;
    switch (v.status) {
    case S::ok: return AETHER_OK;
    case S::unsupported: case S::missing_mask: case S::invalid_mask: return AETHER_ERROR_UNSUPPORTED;
    case S::limit_exceeded: return AETHER_ERROR_LIMIT_EXCEEDED;
    case S::allocation_failed: return AETHER_ERROR_OUT_OF_MEMORY;
    case S::numeric_error: return AETHER_ERROR_INVALID_ARGUMENT;
    case S::frame_failed: return frame_status(v.frame_status);
    default: return AETHER_ERROR_INTERNAL;
    }
}
// Dimensiones físicas de create_scaled: half-up de CSS x cuartos / 4.
bool physical(int32_t css_width, int32_t css_height, uint32_t quarters, int32_t& width, int32_t& height) noexcept {
    if (quarters != 4 && quarters != 5 && quarters != 6 && quarters != 8) return false;
    const int64_t w = (int64_t(css_width) * int64_t(quarters) + 2) / 4;
    const int64_t h = (int64_t(css_height) * int64_t(quarters) + 2) / 4;
    if (w < 0 || h < 0 || w > 8192 || h > 8192 || w * h * 4 > 64LL * 1024 * 1024) return false;
    width = int32_t(w);
    height = int32_t(h);
    return true;
}

#ifdef AETHER_HAS_GPU_D3D11
// El receptor de la ruta general: resuelve, codifica, pinta y presenta.
struct GpuSink final : gen::PreparedSink {
    aether_gpu_surface_s& s;
    r::Viewport viewport;
    uint32_t refusal{AETHER_GPU_REFUSAL_NONE};
    int32_t refused_index{-1};
    bool presented{};
    GpuSink(aether_gpu_surface_s& surface, r::Viewport v) : s(surface), viewport(v) {}

    // T6.10: la GPU remuestrea las capas afines de hasta 4096 px de lado, como
    // cualquier imagen.
    int affine_layer_limit() const noexcept override { return (s.device && s.chain) ? int(g::image_max_side) : 0; }

    bool still_showing() noexcept override {
        if (!s.showing_gpu_frame || !s.device || !s.chain || !s.chain->shown()) return false;
        presented = true;
        return true;
    }

    bool paint(const r::preparation::PreparedFrame& frame,
               std::span<const std::shared_ptr<const r::text::GlyphMaskA8>> masks) noexcept override {
        try {
            if (!s.device || !s.chain) {
                refusal = AETHER_GPU_REFUSAL_DEVICE;
                return false;
            }
            const auto w = uint32_t(viewport.width), h = uint32_t(viewport.height);
            r::resolved::Bindings bindings;
            auto resolved = r::resolved::resolve(frame, w, h, double(viewport.dpi), &bindings);
            if (auto* failure = std::get_if<r::resolved::ResolveFailure>(&resolved)) {
                refusal = AETHER_GPU_REFUSAL_UNSUPPORTED;
                refused_index = int32_t(failure->source);
                return false;
            }
            s.atlas.begin_frame();
            const auto e = g::encode(std::get<r::resolved::Frame>(resolved), s.list, g::GlyphInputs{masks, &s.atlas, bindings.images, &s.images});
            if (e.status != g::EncodeStatus::ok) {
                refusal = e.status == g::EncodeStatus::limit_exceeded ? AETHER_GPU_REFUSAL_LIMIT : AETHER_GPU_REFUSAL_UNSUPPORTED;
                refused_index = int32_t(e.source);
                return false;
            }
            auto st = paint_and_present();
            if (st != g::DeviceStatus::ok) {
                // Dispositivo perdido o fallo del API: se recrea en el cuadro
                // siguiente y este lo pinta la CPU. El atlas ya no vale.
                refusal = AETHER_GPU_REFUSAL_DEVICE;
                s.chain.reset();
                s.device.reset();
                s.atlas = g::GlyphAtlas{};
                s.images = g::ImageAtlas{};
                s.damage.invalidate();
                s.showing_gpu_frame = false;
                return false;
            }
            presented = true;
            s.showing_gpu_frame = true;
            return true;
        } catch (...) {
            refusal = AETHER_GPU_REFUSAL_DEVICE;
            return false;
        }
    }

private:
    g::DeviceStatus paint_and_present() {
        const auto mode = (s.flags & AETHER_GPU_SURFACE_VSYNC) ? g::PresentMode::vsync : g::PresentMode::immediate;
        if (s.full_repaint) {
            const auto st = s.device->render(s.list, *s.chain);
            return st == g::DeviceStatus::ok ? s.chain->present(mode) : st;
        }
        const auto& plan = s.damage.next(s.list, s.chain->buffer_age());
        g::DeviceStatus st{};
        if (plan.changed.nothing() && s.chain->shown()) {
            // Otra lista, la misma imagen: la ventana ya la muestra.
            s.cut.clear();
            st = s.device->render_cut(s.list, s.cut, *s.chain);
            if (st == g::DeviceStatus::ok) s.damage.unchanged();
            return st;
        }
        if (plan.paint.full) {
            st = s.device->render(s.list, *s.chain);
        } else {
            g::cut(s.list, plan.paint, s.cut);
            st = s.device->render_cut(s.list, s.cut, *s.chain);
            if (st == g::DeviceStatus::ok && s.verify && !same_as_full()) return g::DeviceStatus::failed;
        }
        if (st == g::DeviceStatus::ok) st = s.chain->present_region(mode, plan.changed);
        if (st == g::DeviceStatus::ok) s.damage.presented();
        return st;
    }

    // AETHER_DAMAGE_VERIFY: el búfer que se va a presentar contra el mismo
    // cuadro repintado entero en una textura aparte.
    bool same_as_full() {
        std::vector<std::uint8_t> partial, full;
        g::DeviceStatus st{};
        auto target = s.device->create_offscreen(s.list.width, s.list.height, st);
        if (!target || s.device->render(s.list, *target) != g::DeviceStatus::ok || target->read_pixels(full) != g::DeviceStatus::ok ||
            s.chain->read_back_buffer(partial) != g::DeviceStatus::ok) {
            std::fprintf(stderr, "aether: no se pudo comprobar el repintado parcial de la GPU\n");
            return false;
        }
        if (partial == full) return true;
        std::size_t pixels = 0;
        for (std::size_t i = 0; i < full.size(); i += 4) pixels += !std::equal(full.begin() + std::ptrdiff_t(i), full.begin() + std::ptrdiff_t(i) + 4, partial.begin() + std::ptrdiff_t(i));
        std::fprintf(stderr, "aether: repintado parcial de la GPU distinto del entero en %zu pixeles (%ux%u)\n", pixels, unsigned(s.list.width), unsigned(s.list.height));
        return false;
    }
};

bool ensure_device(aether_gpu_surface_s& s, uint32_t w, uint32_t h) {
    if (!s.device) {
        g::d3d11::Options options;
        options.adapter = (s.flags & AETHER_GPU_SURFACE_WARP) ? g::d3d11::Adapter::warp : g::d3d11::Adapter::hardware_or_warp;
        g::DeviceStatus st{};
        s.device = g::d3d11::create_device(options, st);
        if (!s.device) return false;
        s.atlas = g::GlyphAtlas{};
        s.images = g::ImageAtlas{};
        s.damage.invalidate();
    }
    if (!s.chain) {
        g::DeviceStatus st{};
        s.chain = s.device->create_swapchain(s.window, w, h, st);
        s.showing_gpu_frame = false;
        if (!s.chain) return false;
        s.chain_width = w;
        s.chain_height = h;
    } else if (s.chain_width != w || s.chain_height != h) {
        s.showing_gpu_frame = false;
        if (s.chain->resize(w, h) != g::DeviceStatus::ok) {
            s.chain.reset();
            return false;
        }
        s.chain_width = w;
        s.chain_height = h;
    }
    return true;
}

// Sube a la ventana el cuadro que pintó la CPU.
bool present_cpu_frame(aether_gpu_surface_s& s) {
    std::optional<r::Frame> frame;
    if (s.store.copy_confirmed(frame) != r::FrameStatus::ok || !frame) return false;
    if (!s.device || !s.chain) return false;
    s.damage.invalidate();  // lo que se ve ya no sale de una lista de la GPU
    auto st = s.device->upload_pixels(*s.chain, frame->pixels.data(), frame->stride);
    if (st == g::DeviceStatus::ok)
        st = s.chain->present((s.flags & AETHER_GPU_SURFACE_VSYNC) ? g::PresentMode::vsync : g::PresentMode::immediate);
    if (st != g::DeviceStatus::ok) {
        s.chain.reset();
        s.device.reset();
        return false;
    }
    return true;
}
#endif
}  // namespace

#define GPU_SURFACE_CATCH catch (const std::bad_alloc&) { return AETHER_ERROR_OUT_OF_MEMORY; } catch (...) { return AETHER_ERROR_INTERNAL; }

extern "C" {
AETHER_API size_t aether_gpu_surface_report_size(void) { return sizeof(aether_gpu_surface_report_t); }

AETHER_API aether_status_t aether_gpu_surface_create(void* native_window, int32_t css_width, int32_t css_height,
        uint32_t scale_quarters, uint32_t flags, aether_gpu_surface_t* out_surface) {
    if (!out_surface) return AETHER_ERROR_NULL_ARG;
    *out_surface = nullptr;
    try {
        if (flags & ~(AETHER_GPU_SURFACE_VSYNC | AETHER_GPU_SURFACE_CPU_ONLY | AETHER_GPU_SURFACE_WARP)) return AETHER_ERROR_INVALID_ARGUMENT;
        int32_t width = 0, height = 0;
        if (!physical(css_width, css_height, scale_quarters, width, height)) return AETHER_ERROR_INVALID_ARGUMENT;
#ifdef AETHER_HAS_GPU_D3D11
        if (!native_window) return AETHER_ERROR_NULL_ARG;
        auto value = std::make_unique<aether_gpu_surface_s>();
        value->flags = flags;
        value->window = native_window;
        value->full_repaint = g::d3d11::environment_flag("AETHER_GPU_FULL_REPAINT");
        value->verify = g::d3d11::environment_flag("AETHER_DAMAGE_VERIFY");
        auto status = frame_status(value->store.resize({width, height, float(double(scale_quarters) / 4.0)}));
        if (status != AETHER_OK) return status;
        // Sin dispositivo la superficie se crea igual: pinta por la CPU y lo
        // intenta de nuevo en cada cuadro.
        if (width > 0 && height > 0) ensure_device(*value, uint32_t(width), uint32_t(height));
        *out_surface = value.release();
        return AETHER_OK;
#else
        (void)native_window;
        return AETHER_ERROR_UNSUPPORTED;
#endif
    } GPU_SURFACE_CATCH
}

AETHER_API aether_status_t aether_gpu_surface_destroy(aether_gpu_surface_t surface) {
    try {
        if (!surface) return AETHER_OK;
        r::Viewport viewport;
        auto status = frame_status(surface->store.current_viewport(viewport));
        if (status != AETHER_OK) return status;
        delete surface;
        return AETHER_OK;
    } GPU_SURFACE_CATCH
}

AETHER_API aether_status_t aether_gpu_surface_resize(aether_gpu_surface_t surface, int32_t css_width, int32_t css_height) {
    try {
        if (!surface) return AETHER_ERROR_NULL_ARG;
        r::Viewport viewport;
        auto status = frame_status(surface->store.current_viewport(viewport));
        if (status != AETHER_OK) return status;
        const uint32_t quarters = uint32_t(double(viewport.dpi) * 4.0 + 0.5);
        int32_t width = 0, height = 0;
        if (!physical(css_width, css_height, quarters, width, height)) return AETHER_ERROR_INVALID_ARGUMENT;
        return frame_status(surface->store.resize({width, height, viewport.dpi}));
    } GPU_SURFACE_CATCH
}

AETHER_API aether_status_t aether_gpu_surface_render(aether_gpu_surface_t surface, aether_display_list_t list,
        aether_text_host_t text_host, aether_image_store_t images, uint32_t flags, aether_gpu_surface_report_t* report) {
    try {
        if (!surface) return AETHER_ERROR_NULL_ARG;
        r::Viewport viewport;
        auto status = frame_status(surface->store.current_viewport(viewport));
        if (status != AETHER_OK) return status;
        if (!list) return AETHER_ERROR_NULL_ARG;
        if (flags & ~uint32_t(AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE)) return AETHER_ERROR_INVALID_ARGUMENT;
        if (report && report->size != sizeof(*report)) return AETHER_ERROR_INVALID_ARGUMENT;
        // Como aether_surface_render: aproximar exige el informe de la ruta general.
        if ((flags & AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE) && !(report && report->render)) return AETHER_ERROR_INVALID_ARGUMENT;
        if (report && report->render && report->render->size != sizeof(*report->render)) return AETHER_ERROR_INVALID_ARGUMENT;
        if (report && report->render && report->render->issue_capacity && !report->render->issues) return AETHER_ERROR_INVALID_ARGUMENT;
        if (!viewport.width || !viewport.height) return AETHER_ERROR_SUSPENDED;
        static_assert(AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE == gen::diagnostic_flag);
        const std::uint32_t render_flags = flags & AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE;
        gen::Report inner;
        uint32_t path = AETHER_GPU_SURFACE_PATH_NONE, refusal = AETHER_GPU_REFUSAL_NONE;
        int32_t refused_index = -1;
        gen::Outcome outcome;
#ifdef AETHER_HAS_GPU_D3D11
        const bool gpu = !(surface->flags & AETHER_GPU_SURFACE_CPU_ONLY) &&
                         ensure_device(*surface, uint32_t(viewport.width), uint32_t(viewport.height));
        GpuSink sink(*surface, viewport);
        if (!gpu && !(surface->flags & AETHER_GPU_SURFACE_CPU_ONLY)) sink.refusal = AETHER_GPU_REFUSAL_DEVICE;
        outcome = gen::render_display_list(surface->store, list, text_host ? &text_host->host : nullptr, render_flags, viewport.dpi, inner,
                                           images ? &images->registry : nullptr, gpu ? &sink : nullptr);
        refusal = sink.refusal;
        refused_index = sink.refused_index;
        if (!outcome.preparation && outcome.render.status == r::software::Status::ok) {
            if (sink.presented) {
                path = AETHER_GPU_SURFACE_PATH_GPU;
                ++surface->gpu_frames;
            } else {
                path = AETHER_GPU_SURFACE_PATH_CPU;
                ++surface->cpu_frames;
                surface->showing_gpu_frame = false;
                if (!present_cpu_frame(*surface) &&
                    ensure_device(*surface, uint32_t(viewport.width), uint32_t(viewport.height)))
                    present_cpu_frame(*surface);  // un segundo intento con el dispositivo recreado
            }
        }
#else
        outcome = gen::render_display_list(surface->store, list, text_host ? &text_host->host : nullptr, render_flags, viewport.dpi, inner,
                                           images ? &images->registry : nullptr);
        if (!outcome.preparation && outcome.render.status == r::software::Status::ok) {
            path = AETHER_GPU_SURFACE_PATH_CPU;
            ++surface->cpu_frames;
        }
#endif
        if (report) {
            report->path = path;
            report->gpu_refusal = refusal;
            report->gpu_refused_index = refused_index;
            report->gpu_frames = surface->gpu_frames;
            report->cpu_frames = surface->cpu_frames;
            if (auto* out = report->render) {
                out->commands = inner.commands; out->text_commands = inner.text_commands;
                out->glyphs = inner.glyphs; out->missing_glyphs = inner.missing_glyphs;
                out->degraded = inner.degraded; out->dropped = inner.dropped;
                out->retries = inner.retries;
                out->first_issue_index = inner.first_issue_index;
                out->first_issue_tag = inner.first_issue_tag;
                out->first_issue_reason = uint32_t(inner.first_issue_reason);
                out->issue_count = inner.issue_count;
                out->raster_work = inner.raster_work;
                const size_t written = std::min<size_t>(inner.issues.size(), out->issue_capacity);
                for (size_t k = 0; k < written && out->issues; ++k)
                    out->issues[k] = {inner.issues[k].index, inner.issues[k].tag,
                        uint32_t(inner.issues[k].reason), uint32_t(inner.issues[k].action)};
            }
        }
        if (outcome.preparation) return preparation_status(outcome.preparation->code);
        return rendering_status(outcome.render);
    } GPU_SURFACE_CATCH
}
}
