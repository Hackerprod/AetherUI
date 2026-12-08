#pragma once
// INL-01b phase 1: the read accessor of the inline box fragments, declared privately so that the native test can use it before the
// public ABI 0.49 lands (phase 2 moves this declaration into aether.h and deletes this header).
#include <aether/aether.h>
typedef struct {
    uint32_t size;
    aether_rectf border_box;
    aether_thicknessf border;
    aether_thicknessf padding;
    uint32_t flags;
    uint32_t line;
} aether_inline_fragment_t;
#define AETHER_INLINE_FRAGMENT_FIRST 1u
#define AETHER_INLINE_FRAGMENT_LAST 2u
#define AETHER_INLINE_FRAGMENT_BOXED 4u
#define AETHER_INLINE_FRAGMENT_BR 8u
#ifdef __cplusplus
extern "C" {
#endif
AETHER_API int32_t aether_layout_result_get_inline_fragment_count(aether_layout_result_t result, aether_node_t element);
AETHER_API aether_status_t aether_layout_result_get_inline_fragment(aether_layout_result_t result, aether_node_t element, int32_t index, aether_inline_fragment_t* out);
#ifdef __cplusplus
}
#endif
