// Borde ABI del almacen de imagenes de la ruta general del render propio (T4.6).
#include "../rendering/general/image_store_handle.h"
#include <cstring>
#include <new>
#include <string>
#define IMAGE_STORE_CATCH catch (const std::bad_alloc&) { return AETHER_ERROR_OUT_OF_MEMORY; } catch (...) { return AETHER_ERROR_INTERNAL; }
namespace {
// Una clave de fuente mas larga que esto no es una URL razonable.
constexpr std::size_t max_source_bytes = 64u * 1024u;
aether_status_t check_source(const char* source) noexcept {
    if (!source) return AETHER_ERROR_NULL_ARG;
    const std::size_t n = strnlen(source, max_source_bytes + 1);
    if (!n) return AETHER_ERROR_INVALID_ARGUMENT;
    if (n > max_source_bytes) return AETHER_ERROR_LIMIT_EXCEEDED;
    return AETHER_OK;
}
}
AETHER_API aether_status_t aether_image_store_create(aether_image_store_t* out_store) {
    try {
        if (!out_store) return AETHER_ERROR_NULL_ARG;
        *out_store = new aether_image_store_s{};
        return AETHER_OK;
    } IMAGE_STORE_CATCH
}
AETHER_API aether_status_t aether_image_store_destroy(aether_image_store_t store) {
    delete store;
    return AETHER_OK;
}
AETHER_API aether_status_t aether_image_store_add(aether_image_store_t store,
        const char* source, const uint8_t* bytes, size_t byte_count) {
    try {
        if (!store || !bytes) return AETHER_ERROR_NULL_ARG;
        if (auto s = check_source(source); s != AETHER_OK) return s;
        if (!byte_count) return AETHER_ERROR_INVALID_ARGUMENT;
        return store->registry.add(source, bytes, byte_count);
    } IMAGE_STORE_CATCH
}
AETHER_API aether_status_t aether_image_store_add_pixels(aether_image_store_t store,
        const char* source, int32_t width, int32_t height, const uint8_t* pixels, size_t stride) {
    try {
        if (!store || !pixels) return AETHER_ERROR_NULL_ARG;
        if (auto s = check_source(source); s != AETHER_OK) return s;
        return store->registry.add_pixels(source, width, height, pixels, stride);
    } IMAGE_STORE_CATCH
}
AETHER_API aether_status_t aether_image_store_remove(aether_image_store_t store, const char* source) {
    try {
        if (!store) return AETHER_ERROR_NULL_ARG;
        if (auto s = check_source(source); s != AETHER_OK) return s;
        return store->registry.remove(source) ? AETHER_OK : AETHER_ERROR_INVALID_ARGUMENT;
    } IMAGE_STORE_CATCH
}
AETHER_API size_t aether_image_store_count(aether_image_store_t store) {
    return store ? store->registry.size() : 0u;
}
AETHER_API aether_bool_t aether_image_store_dimensions(const char* source,
        aether_sizef* out_size, void* user_data) {
    try {
        if (!user_data) return AETHER_FALSE;
        return aether::rendering::html_ltr::ImageRegistry::dimensions(source, out_size,
            &static_cast<aether_image_store_t>(user_data)->registry);
    } catch (...) { return AETHER_FALSE; }
}
