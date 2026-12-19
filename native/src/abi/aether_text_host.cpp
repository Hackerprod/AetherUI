// Borde ABI del host de texto propio (render propio, ruta general).
#include "../rendering/general/text_host_handle.h"
#include <new>
#include <string>
#include <vector>
namespace g = aether::rendering::general;
#define TEXT_HOST_CATCH catch (const std::bad_alloc&) { return AETHER_ERROR_OUT_OF_MEMORY; } catch (...) { return AETHER_ERROR_INTERNAL; }
AETHER_API aether_status_t aether_text_host_create(aether_text_host_t* out_host) {
    try {
        if (!out_host) return AETHER_ERROR_NULL_ARG;
        *out_host = new aether_text_host_s{};
        return AETHER_OK;
    } TEXT_HOST_CATCH
}
AETHER_API aether_status_t aether_text_host_destroy(aether_text_host_t host) {
    if (!host) return AETHER_OK; // como aether_surface_destroy(NULL)
    delete host;
    return AETHER_OK;
}
namespace {
aether_status_t add_font(aether_text_host_t host,const char* family,int32_t weight,int32_t style,
        const uint8_t* bytes,size_t size) {
    try {
        if (!host || !family || !bytes) return AETHER_ERROR_NULL_ARG;
        if (!size || style < -1 || style > AETHER_FONT_FACE_STYLE_OBLIQUE) return AETHER_ERROR_INVALID_ARGUMENT;
        if (size > aether::rendering::text::max_font_bytes) return AETHER_ERROR_LIMIT_EXCEEDED;
        switch (host->host.add_font(family, weight, std::vector<std::uint8_t>(bytes, bytes + size), style)) {
        case g::TextHost::AddStatus::ok: return AETHER_OK;
        case g::TextHost::AddStatus::invalid: return AETHER_ERROR_INVALID_ARGUMENT;
        case g::TextHost::AddStatus::limit: return AETHER_ERROR_LIMIT_EXCEEDED;
        default: return AETHER_ERROR_UNSUPPORTED;
        }
    } TEXT_HOST_CATCH
}
// Limites de la cadena de reserva: suficientes para cualquier pila CSS real.
constexpr std::size_t max_fallback_families = 64;
constexpr std::size_t max_fallback_family_bytes = 256;
}
AETHER_API aether_status_t aether_text_host_add_font(aether_text_host_t host,
        const char* family, int32_t weight, const uint8_t* bytes, size_t size) {
    return add_font(host, family, weight, -1, bytes, size);
}
AETHER_API aether_status_t aether_text_host_add_font_ex(aether_text_host_t host,
        const char* family, int32_t weight, int32_t style, const uint8_t* bytes, size_t size) {
    return add_font(host, family, weight, style, bytes, size);
}
AETHER_API aether_status_t aether_text_host_set_kerning(aether_text_host_t host, aether_bool_t enabled) {
    try {
        if (!host) return AETHER_ERROR_NULL_ARG;
        host->host.set_kerning(enabled != 0);
        return AETHER_OK;
    } TEXT_HOST_CATCH
}
AETHER_API aether_status_t aether_text_host_set_shaping(aether_text_host_t host, aether_bool_t enabled) {
    try {
        if (!host) return AETHER_ERROR_NULL_ARG;
        host->host.set_shaping(enabled != 0);
        return AETHER_OK;
    } TEXT_HOST_CATCH
}
AETHER_API aether_status_t aether_text_host_set_base_direction(aether_text_host_t host, int32_t direction) {
    try {
        if (!host) return AETHER_ERROR_NULL_ARG;
        using Dir = aether::rendering::general::TextHost::BaseDirection;
        switch (direction) {
            case AETHER_TEXT_DIRECTION_LTR: host->host.set_base_direction(Dir::ltr); break;
            case AETHER_TEXT_DIRECTION_RTL: host->host.set_base_direction(Dir::rtl); break;
            case AETHER_TEXT_DIRECTION_AUTO: host->host.set_base_direction(Dir::first_strong); break;
            default: return AETHER_ERROR_INVALID_ARGUMENT;
        }
        return AETHER_OK;
    } TEXT_HOST_CATCH
}
AETHER_API aether_status_t aether_text_host_set_fallback_families(aether_text_host_t host,
        const char* const* families, size_t count) {
    try {
        if (!host) return AETHER_ERROR_NULL_ARG;
        if (count && !families) return AETHER_ERROR_NULL_ARG;
        if (count > max_fallback_families) return AETHER_ERROR_LIMIT_EXCEEDED;
        std::vector<std::string> list;
        list.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            if (!families[i]) return AETHER_ERROR_NULL_ARG;
            size_t n = 0;
            while (n <= max_fallback_family_bytes && families[i][n]) ++n;
            if (n > max_fallback_family_bytes) return AETHER_ERROR_LIMIT_EXCEEDED;
            if (!n) return AETHER_ERROR_INVALID_ARGUMENT;
            list.emplace_back(families[i], n);
        }
        host->host.set_fallback_families(std::move(list));
        return AETHER_OK;
    } TEXT_HOST_CATCH
}
AETHER_API aether_status_t aether_text_host_add_alias(aether_text_host_t host,
        const char* alias, const char* family) {
    try {
        if (!host || !alias || !family) return AETHER_ERROR_NULL_ARG;
        return host->host.add_alias(alias, family) ? AETHER_OK : AETHER_ERROR_INVALID_ARGUMENT;
    } TEXT_HOST_CATCH
}
AETHER_API aether_text_metrics_t aether_text_host_measure_contextual(const char* text,
        const aether_computed_style_t* style, float used_line_height, float max_width, void* user_data) {
    auto* host = static_cast<aether_text_host_t>(user_data);
    if (!host) return aether_text_metrics_t{0, 0, 0};
    return host->host.measure(text, style, used_line_height, max_width);
}
AETHER_API aether_text_metrics_t aether_text_host_measure(const char* text,
        const aether_computed_style_t* style, float max_width, void* user_data) {
    auto* host = static_cast<aether_text_host_t>(user_data);
    if (!host || !style) return aether_text_metrics_t{0, 0, 0};
    // Proyeccion plana heredada: multiplicador de font-size (ver cabecera).
    const float used = style->line_height > 0 && style->font_size > 0 ? style->line_height * style->font_size : -1.f;
    return host->host.measure(text, style, used, max_width);
}
AETHER_API aether_status_t aether_text_host_font_metrics(const aether_computed_style_t* style,
        aether_font_metrics_t* out, void* user_data) {
    auto* host = static_cast<aether_text_host_t>(user_data);
    if (!host || !style || !out) return AETHER_ERROR_NULL_ARG;
    return host->host.font_metrics(style, out) ? AETHER_OK : AETHER_ERROR_UNSUPPORTED;
}
