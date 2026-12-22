#ifndef AETHER_AETHER_H
#define AETHER_AETHER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef _WIN32
    #ifdef AETHER_EXPORTS
        #define AETHER_API __declspec(dllexport)
    #else
        #define AETHER_API __declspec(dllimport)
    #endif
#else
    #define AETHER_API __attribute__((visibility("default")))
#endif

/* ── Status & Lifecycle ────────────────────────────────────────────── */

/* ABI introspection
 *
 * The packed version uses 8 bits for major, 8 bits for minor, and 16 bits for
 * patch. Before ABI 1.0, minor releases may contain breaking changes. After
 * ABI 1.0, a major-version change denotes an incompatible ABI.
 */
#define AETHER_ABI_VERSION_MAJOR 0u
#define AETHER_ABI_VERSION_MINOR 55u
#define AETHER_ABI_VERSION_PATCH 0u

#define AETHER_ABI_VERSION_MAKE(major, minor, patch) \
    ((((uint32_t)(major) & UINT32_C(0xff)) << 24) | \
     (((uint32_t)(minor) & UINT32_C(0xff)) << 16) | \
      ((uint32_t)(patch) & UINT32_C(0xffff)))
#define AETHER_ABI_VERSION_GET_MAJOR(version) (((uint32_t)(version) >> 24) & UINT32_C(0xff))
#define AETHER_ABI_VERSION_GET_MINOR(version) (((uint32_t)(version) >> 16) & UINT32_C(0xff))
#define AETHER_ABI_VERSION_GET_PATCH(version) ((uint32_t)(version) & UINT32_C(0xffff))
#define AETHER_ABI_VERSION_CURRENT \
    AETHER_ABI_VERSION_MAKE(AETHER_ABI_VERSION_MAJOR, AETHER_ABI_VERSION_MINOR, AETHER_ABI_VERSION_PATCH)

typedef uint64_t aether_capabilities_t;

/* Each bit represents a tested public pipeline, not the mere presence of a
   symbol. In particular, STYLE_RUNTIME refers to the aether_style_runtime_*
   cascade API; it does not advertise legacy or experimental CSS entrypoints. */
#define AETHER_CAPABILITY_NATIVE_SURFACE (UINT64_C(1) << 7)
#define AETHER_CAPABILITY_NATIVE_HTML_LTR (UINT64_C(1) << 8)
/* aether_layout_set_text_measure_options (aether_contextual_layout.h), ABI 0.41. */
#define AETHER_CAPABILITY_TEXT_MEASURE_OPTIONS (UINT64_C(1) << 9)
/* @font-face face table, host load state and the used font family
   (aether_style_runtime_font_face_*, aether_computed_style_t.font_used_family), ABI 0.42. */
#define AETHER_CAPABILITY_FONT_FACES (UINT64_C(1) << 10)
/* aether_layout_set_scrollbar_model (aether_contextual_layout.h): classic, layout-taking scrollbars, ABI 0.47. */
#define AETHER_CAPABILITY_SCROLLBAR_MODEL (UINT64_C(1) << 11)
/* aether_layout_set_font_metrics (aether_contextual_layout.h): host font ascent / descent / x-height for `vertical-align`, ABI 0.48. */
#define AETHER_CAPABILITY_FONT_METRICS (UINT64_C(1) << 12)
/* aether_layout_result_get_inline_fragment_count / aether_layout_result_get_inline_fragment: the per-line rectangles of non-atomic inline
   elements (INL-01b), ABI 0.49. */
#define AETHER_CAPABILITY_INLINE_FRAGMENTS (UINT64_C(1) << 13)
/* aether_text_edit.h: single-line text editing, a document-independent state transformer (aether_text_edit_apply) plus caret paint and
   geometry on the display-list builder (aether_display_list_builder_set_text_edit_view / _text_edit_*), TEXT-EDIT P1, ABI 0.50. */
#define AETHER_CAPABILITY_TEXT_EDIT (UINT64_C(1) << 14)
/* aether_display_list_builder_set_opacity_groups: opacity groups in the public display list
   (AETHER_PAINT_BEGIN/END_OPACITY_GROUP), ABI 0.52. */
#define AETHER_CAPABILITY_OPACITY_GROUPS (UINT64_C(1) << 15)
#define AETHER_CAPABILITY_DOM           (UINT64_C(1) << 0)
#define AETHER_CAPABILITY_STYLE_RUNTIME (UINT64_C(1) << 1)
#define AETHER_CAPABILITY_LAYOUT        (UINT64_C(1) << 2)
#define AETHER_CAPABILITY_DISPLAY_LIST  (UINT64_C(1) << 3)
#define AETHER_CAPABILITY_RENDER_PLAN   (UINT64_C(1) << 4)
#define AETHER_CAPABILITY_INPUT_HIT_TEST (UINT64_C(1) << 5)
#define AETHER_CAPABILITY_LAYOUT_TRANSITION_CONTEXT (UINT64_C(1) << 6)

AETHER_API uint32_t              aether_abi_version(void);
AETHER_API aether_capabilities_t aether_abi_capabilities(void);
AETHER_API size_t                aether_computed_style_size(void);

typedef int32_t aether_status_t;
#define AETHER_OK                   0
#define AETHER_ERROR_NULL_ARG      -1
#define AETHER_ERROR_INVALID_STATE -2
#define AETHER_ERROR_OUT_OF_MEMORY -3
#define AETHER_ERROR_DISPOSED      -4
#define AETHER_ERROR_PARSE_FAILED  -5
#define AETHER_ERROR_INVALID_ARGUMENT -6
#define AETHER_ERROR_WRONG_THREAD -7
#define AETHER_ERROR_NO_FRAME -8
#define AETHER_ERROR_BUFFER_TOO_SMALL -9
#define AETHER_ERROR_UNSUPPORTED -10
#define AETHER_ERROR_LIMIT_EXCEEDED -11
#define AETHER_ERROR_SUSPENDED -12
#define AETHER_ERROR_EXHAUSTED -13
#define AETHER_ERROR_INTERNAL -14


typedef int32_t aether_bool_t;
#define AETHER_TRUE  1
#define AETHER_FALSE 0

AETHER_API const char* aether_status_message(aether_status_t status);
AETHER_API void        aether_string_free(char* str);

/* ── Primitives ────────────────────────────────────────────────────── */

typedef struct { float x, y; }                  aether_pointf;
typedef struct { float width, height; }         aether_sizef;
typedef struct { float x, y, width, height; }   aether_rectf;
typedef struct { float left, top, right, bottom; } aether_thicknessf;

AETHER_API aether_bool_t aether_rectf_contains(aether_rectf r, aether_pointf p);
AETHER_API aether_rectf  aether_rectf_deflate(aether_rectf r, aether_thicknessf t);
AETHER_API aether_rectf  aether_rectf_inflate(aether_rectf r, float v);
AETHER_API aether_rectf  aether_rectf_offset(aether_rectf r, float dx, float dy);
AETHER_API aether_rectf  aether_rectf_from_edges(float left, float top, float right, float bottom);
AETHER_API float         aether_thicknessf_horizontal(aether_thicknessf t);
AETHER_API float         aether_thicknessf_vertical(aether_thicknessf t);

typedef struct { float r, g, b, a; }            aether_color_rgba;
typedef struct { aether_color_rgba left, top, right, bottom; } aether_color_edges;

/* Border styles are kept per edge, just like widths and colors.  The values
   intentionally follow the CSS keyword family instead of exposing renderer
   implementation details to bindings. */
typedef enum {
    AETHER_BORDER_STYLE_NONE = 0,
    AETHER_BORDER_STYLE_HIDDEN,
    AETHER_BORDER_STYLE_DOTTED,
    AETHER_BORDER_STYLE_DASHED,
    AETHER_BORDER_STYLE_SOLID,
    AETHER_BORDER_STYLE_DOUBLE,
    AETHER_BORDER_STYLE_GROOVE,
    AETHER_BORDER_STYLE_RIDGE,
    AETHER_BORDER_STYLE_INSET,
    AETHER_BORDER_STYLE_OUTSET
} aether_border_style_t;

typedef struct { int32_t left, top, right, bottom; } aether_border_style_edges;

typedef struct {
    float top_left_x, top_left_y, top_right_x, top_right_y;
    float bottom_right_x, bottom_right_y, bottom_left_x, bottom_left_y;
} aether_corner_radii;

/* A single CSS shadow. A list owns its contiguous item storage; use the
   shadow-list helpers below to copy, compare, or release it. */
typedef struct {
    float offset_x;
    float offset_y;
    float blur_radius;
    float spread_radius;
    aether_color_rgba color;
    aether_bool_t     inset;
} aether_shadow;

/* ABI 0.51: decoracion de texto de un DRAW_TEXT / DRAW_TEXT_GRADIENT / DRAW_TEXT_SHADOW
   (CSS text-decoration-line, -style, -color y -thickness). Todo a cero = sin decoracion,
   que es lo que pintaba cualquier lista anterior a 0.51. Las lineas se pintan con las
   metricas de la fuente (post y OS/2) en la posicion de la linea base del texto. */
#define AETHER_TEXT_DECORATION_UNDERLINE    UINT32_C(1)
#define AETHER_TEXT_DECORATION_OVERLINE     UINT32_C(2)
#define AETHER_TEXT_DECORATION_LINE_THROUGH UINT32_C(4)
#define AETHER_TEXT_DECORATION_STYLE_SOLID  0
#define AETHER_TEXT_DECORATION_STYLE_DOUBLE 1
#define AETHER_TEXT_DECORATION_STYLE_DOTTED 2
#define AETHER_TEXT_DECORATION_STYLE_DASHED 3
#define AETHER_TEXT_DECORATION_STYLE_WAVY   4
typedef struct {
    uint32_t          lines;     /* AETHER_TEXT_DECORATION_* combinados; 0 = ninguna */
    int32_t           style;     /* AETHER_TEXT_DECORATION_STYLE_* */
    aether_color_rgba color;     /* a == 0: el color del texto (currentcolor). Para una
                                    decoracion transparente, deja lines a 0. */
    float             thickness; /* px; 0 o negativo = el grosor que da la fuente (auto/from-font) */
} aether_text_decoration;

typedef struct {
    aether_shadow* items;
    int32_t        count;
} aether_shadow_list;

/* A copy leaves its destination as a deep copy on success and as the canonical
   empty list on failure. A list with count zero must have a null items pointer. */
AETHER_API aether_bool_t aether_shadow_list_copy(const aether_shadow_list* source,
                                                  aether_shadow_list* destination);
AETHER_API aether_bool_t aether_shadow_list_equal(const aether_shadow_list* left,
                                                   const aether_shadow_list* right);
AETHER_API void          aether_shadow_list_free(aether_shadow_list* list);

/* ── CSS Value Types ───────────────────────────────────────────────── */

typedef enum {
    AETHER_CSS_UNIT_AUTO = 0,
    AETHER_CSS_UNIT_PX,
    AETHER_CSS_UNIT_PERCENT,
    AETHER_CSS_UNIT_EM,
    AETHER_CSS_UNIT_REM,
    AETHER_CSS_UNIT_VW,
    AETHER_CSS_UNIT_VH,
    AETHER_CSS_UNIT_LINEAR,
    /* Appended in ABI 0.39: min(vw, vh) / max(vw, vh) percentages of the
       viewport (CSS "vmin"/"vmax"). The dynamic/small/large viewport units
       dvh/svh/lvh (and dvw/svw/lvw) are accepted by the parsers and map to
       VH/VW because the engine has a single static viewport. VMIN/VMAX cannot
       be folded into the LINEAR form, so calc() with them is not representable
       by aether_css_length_try_parse. */
    AETHER_CSS_UNIT_VMIN,
    AETHER_CSS_UNIT_VMAX
} aether_css_unit_t;

typedef struct {
    float value;
    aether_css_unit_t unit;
    float linear_percent;
    float linear_em;
    float linear_rem;
    float linear_vw;
    float linear_vh;
} aether_css_length;

/* A gradient stop keeps its authored <length-percentage> symbolic until the
   final gradient line is known at paint time. `offset` is the resolved 0..1
   value carried only by paint commands. */
typedef struct {
    aether_color_rgba color;
    aether_css_length position;
    float             offset;
    aether_bool_t     has_position;
} aether_gradient_stop;

typedef struct {
    float direction_x;
    float direction_y;
    aether_gradient_stop* stops;
    int32_t               stop_count;
} aether_linear_gradient;

AETHER_API void aether_linear_gradient_free(aether_linear_gradient* g);

/* flex-basis needs to distinguish auto (use the main-size property), content
   (intrinsic content size), and a concrete CSS length. A plain length cannot
   preserve that distinction because both auto and content defer resolution. */
typedef enum {
    AETHER_FLEX_BASIS_AUTO = 0,
    AETHER_FLEX_BASIS_CONTENT,
    AETHER_FLEX_BASIS_LENGTH
} aether_flex_basis_kind_t;

typedef struct {
    int32_t           kind;
    aether_css_length length;
} aether_flex_basis;

/* CSS Backgrounds & Borders §4.1: every corner has independent horizontal
   and vertical radii. Keep symbolic lengths until the border box is known. */
typedef struct { aether_css_length horizontal, vertical; } aether_corner_radius;
typedef struct {
    aether_corner_radius top_left, top_right, bottom_right, bottom_left;
} aether_border_radii;

AETHER_API aether_css_length aether_css_length_auto(void);
AETHER_API aether_css_length aether_css_length_zero(void);
AETHER_API aether_bool_t     aether_css_length_is_auto(aether_css_length l);
AETHER_API float             aether_css_length_resolve(aether_css_length l, float reference,
                                float font_size, float root_font_size,
                                float viewport_width, float viewport_height);
AETHER_API float             aether_css_length_resolve_scaled(aether_css_length l, float reference,
                                float font_size, float root_font_size,
                                float viewport_width, float viewport_height, uint32_t scale_quarters);
AETHER_API aether_bool_t     aether_css_length_try_parse(const char* input, aether_css_length* out);

AETHER_API aether_bool_t     aether_color_rgba_try_parse(const char* input, aether_color_rgba* out);

typedef struct {
    aether_css_length left, top, right, bottom;
} aether_css_edges;

AETHER_API aether_css_edges aether_css_edges_zero(void);

/* CSS background layers are painted from the last declared layer to the first,
   above background-color. Resource loading remains outside the core: an image
   layer carries its normalized UTF-8 source for the binding to resolve. */
typedef enum {
    AETHER_BACKGROUND_LAYER_LINEAR_GRADIENT = 0,
    AETHER_BACKGROUND_LAYER_IMAGE_URL
} aether_background_layer_kind_t;

typedef enum {
    AETHER_BACKGROUND_SIZE_AUTO = 0,
    AETHER_BACKGROUND_SIZE_EXPLICIT,
    AETHER_BACKGROUND_SIZE_COVER,
    AETHER_BACKGROUND_SIZE_CONTAIN
} aether_background_size_kind_t;

typedef enum {
    AETHER_BACKGROUND_REPEAT = 0,
    AETHER_BACKGROUND_NO_REPEAT,
    AETHER_BACKGROUND_SPACE,
    AETHER_BACKGROUND_ROUND
} aether_background_repeat_t;

typedef struct {
    int32_t                kind;
    aether_linear_gradient gradient;
    char*                  image_source;
    aether_css_length      position_x;
    aether_css_length      position_y;
    int32_t                size_kind;
    aether_css_length      size_x;
    aether_css_length      size_y;
    int32_t                repeat_x;
    int32_t                repeat_y;
} aether_background_layer;

typedef struct {
    aether_background_layer* items;
    int32_t                  count;
} aether_background_layer_list;

AETHER_API aether_bool_t aether_background_layer_list_copy(const aether_background_layer_list* source,
                                                             aether_background_layer_list* destination);
AETHER_API aether_bool_t aether_background_layer_list_equal(const aether_background_layer_list* left,
                                                              const aether_background_layer_list* right);
AETHER_API void          aether_background_layer_list_free(aether_background_layer_list* list);

/* Backdrop filters preserve the complete ordered operation model even though v1
   currently parses blur(). Future compositor operations use scalar_amount while
   blur uses length_amount. */
typedef enum {
    AETHER_BACKDROP_FILTER_BLUR = 0,
    AETHER_BACKDROP_FILTER_BRIGHTNESS,
    AETHER_BACKDROP_FILTER_CONTRAST,
    AETHER_BACKDROP_FILTER_SATURATE
} aether_backdrop_filter_kind_t;

typedef struct {
    int32_t           kind;
    aether_css_length length_amount;
    float             scalar_amount;
} aether_backdrop_filter;

typedef struct {
    aether_backdrop_filter* items;
    int32_t                 count;
} aether_backdrop_filter_list;

AETHER_API aether_bool_t aether_backdrop_filter_list_copy(const aether_backdrop_filter_list* source,
                                                            aether_backdrop_filter_list* destination);
AETHER_API aether_bool_t aether_backdrop_filter_list_equal(const aether_backdrop_filter_list* left,
                                                             const aether_backdrop_filter_list* right);
AETHER_API void          aether_backdrop_filter_list_free(aether_backdrop_filter_list* list);

/* CSS transforms retain their authored operations until paint time: percentage
   translations and transform-origin both need the element border-box, which is
   deliberately unavailable during cascade.  The values are normalized into a
   small 2D operation set rather than preserving parser strings. */
typedef enum {
    AETHER_TRANSFORM_TRANSLATE = 0,
    AETHER_TRANSFORM_SCALE,
    AETHER_TRANSFORM_ROTATE,
    AETHER_TRANSFORM_SKEW_X,
    AETHER_TRANSFORM_SKEW_Y,
    AETHER_TRANSFORM_MATRIX
} aether_transform_operation_kind_t;

typedef struct {
    int32_t           kind;
    aether_css_length x;
    aether_css_length y;
    float             scalar_x;
    float             scalar_y;
    float             angle_radians;
    float             matrix_a;
    float             matrix_b;
    float             matrix_c;
    float             matrix_d;
    float             matrix_e;
    float             matrix_f;
} aether_transform_operation;

typedef struct {
    aether_transform_operation* items;
    int32_t                     count;
} aether_transform_list;

typedef struct {
    aether_css_length x;
    aether_css_length y;
} aether_transform_origin;

/* Row-vector affine matrix matching the native transform primitives used by
   Direct2D, Skia and CoreGraphics adapters: x' = x*m11 + y*m21 + dx and
   y' = x*m12 + y*m22 + dy. */
typedef struct {
    float m11, m12;
    float m21, m22;
    float dx, dy;
} aether_transform_matrix;

AETHER_API aether_bool_t aether_transform_list_copy(const aether_transform_list* source,
                                                      aether_transform_list* destination);
AETHER_API aether_bool_t aether_transform_list_equal(const aether_transform_list* left,
                                                       const aether_transform_list* right);
AETHER_API void          aether_transform_list_free(aether_transform_list* list);

/* ── CSS Enums (ComputedStyle) ─────────────────────────────────────── */

typedef enum {
    AETHER_DISPLAY_NONE = 0,
    AETHER_DISPLAY_BLOCK,
    AETHER_DISPLAY_INLINE,
    AETHER_DISPLAY_INLINE_BLOCK,
    AETHER_DISPLAY_FLEX,
    AETHER_DISPLAY_LINE_BREAK,
    AETHER_DISPLAY_TABLE,
    AETHER_DISPLAY_TABLE_ROW,
    AETHER_DISPLAY_TABLE_CELL,
    // Appended for ABI stability. Bounded HTML flex-wrapper profile.
    AETHER_DISPLAY_CONTENTS,
    // Appended in ABI 0.40: computed values only. Layout treats all five as block
    // (row groups are transparent to table layout; markers/captions are not laid out yet).
    AETHER_DISPLAY_LIST_ITEM,           // 10
    AETHER_DISPLAY_TABLE_ROW_GROUP,     // 11
    AETHER_DISPLAY_TABLE_HEADER_GROUP,  // 12
    AETHER_DISPLAY_TABLE_FOOTER_GROUP,  // 13
    AETHER_DISPLAY_TABLE_CAPTION,       // 14
    // Appended in ABI 0.43 (P0-05): the inline-level flex container. Computed value `inline-flex`; layout
    // lays it out as a flex container that takes part in an inline formatting context as an atomic inline
    // box, and blockifies it to `flex` when it is absolutely positioned.
    AETHER_DISPLAY_INLINE_FLEX,         // 15
    // Appended in ABI 0.44 (P0-04): the block-level grid container. Computed value `grid`; layout runs the CSS Grid
    // Layout 1 track sizing and placement algorithms (explicit and implicit tracks, spans, gaps, alignment). The
    // track lists and placement live in a private style sidecar, not in this struct. `inline-grid` is not supported
    // (the declaration is dropped like any unsupported value).
    AETHER_DISPLAY_GRID                 // 16
} aether_display_kind_t;

typedef enum {
    AETHER_POSITION_STATIC = 0,
    AETHER_POSITION_RELATIVE,
    AETHER_POSITION_ABSOLUTE,
    AETHER_POSITION_FIXED
} aether_position_kind_t;

typedef enum {
    AETHER_FLEX_DIRECTION_ROW = 0,
    AETHER_FLEX_DIRECTION_COLUMN = 1,
    AETHER_FLEX_DIRECTION_ROW_REVERSE = 2,
    AETHER_FLEX_DIRECTION_COLUMN_REVERSE = 3
} aether_flex_direction_t;

typedef enum {
    /* Historical START/END values follow flex main-start/main-end. */
    AETHER_JUSTIFY_START = 0,
    AETHER_JUSTIFY_CENTER = 1,
    AETHER_JUSTIFY_END = 2,
    AETHER_JUSTIFY_SPACE_BETWEEN = 3,
    AETHER_JUSTIFY_FLEX_START = AETHER_JUSTIFY_START,
    AETHER_JUSTIFY_FLEX_END = AETHER_JUSTIFY_END,
    AETHER_JUSTIFY_LOGICAL_START = 4,
    AETHER_JUSTIFY_LOGICAL_END = 5,
    /* Appended in ABI 0.45 (P0-05b): flex space-around / space-evenly (the grid keyword still travels in the sidecar). */
    AETHER_JUSTIFY_SPACE_AROUND = 6,
    AETHER_JUSTIFY_SPACE_EVENLY = 7
} aether_justify_content_t;

typedef enum {
    AETHER_ALIGN_STRETCH = 0,
    AETHER_ALIGN_START,
    AETHER_ALIGN_CENTER,
    AETHER_ALIGN_END,
    /* Appended in ABI 0.45 (P0-05b): first-baseline alignment (flex rows only; elsewhere it behaves as start). */
    AETHER_ALIGN_BASELINE
} aether_align_items_t;

/* align-self has the same resolved values as align-items, plus auto to inherit the
   flex container's cross-axis alignment. Keeping it distinct prevents auto from
   being conflated with stretch in the computed-style ABI. */
typedef enum {
    AETHER_ALIGN_SELF_AUTO = -1,
    AETHER_ALIGN_SELF_STRETCH = AETHER_ALIGN_STRETCH,
    AETHER_ALIGN_SELF_START = AETHER_ALIGN_START,
    AETHER_ALIGN_SELF_CENTER = AETHER_ALIGN_CENTER,
    AETHER_ALIGN_SELF_END = AETHER_ALIGN_END,
    AETHER_ALIGN_SELF_BASELINE = AETHER_ALIGN_BASELINE /* appended in ABI 0.45 (P0-05b) */
} aether_align_self_t;

typedef enum {
    AETHER_TEXT_ALIGN_START = 0,
    AETHER_TEXT_ALIGN_CENTER,
    AETHER_TEXT_ALIGN_END,
    /* Physical values remain distinct from logical start/end so direction and
       writing-mode can resolve them later without losing cascade semantics. */
    AETHER_TEXT_ALIGN_LEFT,
    AETHER_TEXT_ALIGN_RIGHT,
    AETHER_TEXT_ALIGN_JUSTIFY
} aether_text_align_t;

typedef enum {
    AETHER_TEXT_TRANSFORM_NONE = 0,
    AETHER_TEXT_TRANSFORM_CAPITALIZE,
    AETHER_TEXT_TRANSFORM_UPPERCASE,
    AETHER_TEXT_TRANSFORM_LOWERCASE
} aether_text_transform_t;

/* CSS Text Level 3 white-space processing.  This remains a computed-style
   value because inline layout, intrinsic sizing, and display-list text runs
   must all consume the same preservation and line-break semantics. */
typedef enum {
    AETHER_WHITE_SPACE_NORMAL = 0,
    AETHER_WHITE_SPACE_NOWRAP,
    AETHER_WHITE_SPACE_PRE,
    AETHER_WHITE_SPACE_PRE_WRAP,
    AETHER_WHITE_SPACE_PRE_LINE
} aether_white_space_t;

typedef enum {
    AETHER_FONT_WEIGHT_THIN       = 100,
    AETHER_FONT_WEIGHT_EXTRA_LIGHT = 200,
    AETHER_FONT_WEIGHT_LIGHT      = 300,
    AETHER_FONT_WEIGHT_NORMAL     = 400,
    AETHER_FONT_WEIGHT_MEDIUM     = 500,
    AETHER_FONT_WEIGHT_SEMI_BOLD  = 600,
    AETHER_FONT_WEIGHT_BOLD       = 700,
    AETHER_FONT_WEIGHT_EXTRA_BOLD = 800,
    AETHER_FONT_WEIGHT_BLACK      = 900
} aether_font_weight_t;

typedef enum {
    AETHER_BOX_SIZING_CONTENT_BOX = 0,
    AETHER_BOX_SIZING_BORDER_BOX
} aether_box_sizing_t;

typedef enum {
    AETHER_OVERFLOW_VISIBLE = 0,
    AETHER_OVERFLOW_HIDDEN,
    AETHER_OVERFLOW_AUTO,
    AETHER_OVERFLOW_SCROLL,
    /* CSS Overflow 3: like hidden, but never a scroll container and never
       programmatically or user scrollable. Clips at the padding box with the
       default overflow-clip-margin of zero. */
    AETHER_OVERFLOW_CLIP
} aether_overflow_kind_t;

typedef enum {
    AETHER_CURSOR_DEFAULT = 0,
    AETHER_CURSOR_POINTER,
    AETHER_CURSOR_TEXT
} aether_cursor_kind_t;

typedef enum {
    AETHER_POINTER_EVENTS_AUTO = 0,
    AETHER_POINTER_EVENTS_NONE
} aether_pointer_events_t;

/* ── Transitions (computed style fields) ──────────────────────────── */

/* v1 animatable computed-style properties. The runtime consumes these bits
   to decide which values may interpolate on a state-triggered style change.
   Only opacity and transform are animatable in this slice; color and other
   properties are out of scope and never start a transition. */
typedef enum {
    AETHER_TRANSITION_PROPERTY_OPACITY   = 1 << 0,
    AETHER_TRANSITION_PROPERTY_TRANSFORM = 1 << 1
} aether_transition_property_e;

/* Standard CSS transition-timing-function keywords, mapped to the cubic
   bezier curves defined by the spec:
   linear = linear, ease = cubic-bezier(.25,.1,.25,1),
   ease-in = cubic-bezier(.42,0,1,1), ease-out = cubic-bezier(0,0,.58,1),
   ease-in-out = cubic-bezier(.42,0,.58,1). */
typedef enum {
    AETHER_TRANSITION_TIMING_LINEAR = 0,
    AETHER_TRANSITION_TIMING_EASE,
    AETHER_TRANSITION_TIMING_EASE_IN,
    AETHER_TRANSITION_TIMING_EASE_OUT,
    AETHER_TRANSITION_TIMING_EASE_IN_OUT
} aether_transition_timing_t;

/* ── ComputedStyle (blittable flat struct) ─────────────────────────── */

typedef struct {
    /* Layout */
    int32_t           display;
    int32_t           flex_direction;
    int32_t           justify_content;
    int32_t           align_items;
    int32_t           align_self;
    float             flex_grow;
    float             flex_shrink;
    aether_flex_basis flex_basis;
    aether_bool_t     flex_wrap;
    float             gap;
    int32_t           position;
    aether_css_edges  inset;

    /* Sizing */
    aether_css_length width;
    aether_css_length height;
    aether_css_length min_width;
    aether_css_length min_height;
    aether_css_length max_width;
    aether_css_length max_height;
    aether_css_edges  margin;
    aether_css_edges  padding;
    aether_css_edges  border_width;
    int32_t           box_sizing;

    /* Paint */
    aether_color_rgba color;
    aether_color_rgba background_color;
    aether_background_layer_list background_layers;
    aether_backdrop_filter_list backdrop_filters;
    aether_color_rgba border_color;
    aether_color_edges border_colors;
    aether_border_style_edges border_styles;
    aether_bool_t     has_text_gradient;
    aether_linear_gradient text_gradient;

    /* Post-layout paint/hit-test transforms. They are not inherited, but their
       Display List brackets scope over the element's entire descendant subtree. */
    aether_transform_list   transforms;
    aether_transform_origin transform_origin;

    /* CSS shadow lists, each in declaration order. text-shadow inherits;
       box-shadow does not. */
    aether_shadow_list text_shadows;
    aether_shadow_list box_shadows;

    /* Border radius + opacity */
    aether_border_radii border_radii;
    float             opacity;

    /* Typography */
    char              font_family[64];
    float             font_size;
    int32_t           font_weight;
    float             line_height;
    int32_t           text_align;
    int32_t           text_transform;
    int32_t           white_space;

    /* Misc */
    int32_t           overflow_x;
    int32_t           overflow_y;
    int32_t           cursor;
    int32_t           pointer_events;
    aether_bool_t     visible;

    /* Stacking (global z-index paint order). z_index_kind is
       aether_z_index_kind_t: AUTO means the value is ignored and the element
       paints in the in-flow phase; INTEGER means z_index participates in the
       paint-order classification. Defaults are AUTO/0. */
    int32_t           z_index;
    int32_t           z_index_kind;

    /* Transitions. Field layout (appended at the end of the struct, ABI 0.33.0):
         transition_properties  int32   bitmask of aether_transition_property_e
         transition_duration    float   seconds; 0 = no transition
         transition_delay       float   seconds
         transition_timing      int32   aether_transition_timing_t
       Bindings mirror these four trailing fields in their raw computed-style
       copy so the managed struct size stays byte-identical. Defaults are
       none/0s/0s/LINEAR. */
    int32_t           transition_properties;
    float             transition_duration;
    float             transition_delay;
    int32_t           transition_timing;

    /* Appended in ABI 0.42 (computed values only, never inherited): the family that text of this
       element is measured and painted with. Empty = use font_family. Otherwise either
       "@aether-face:<id>" (an @font-face face whose host state is loaded; <id> is
       aether_font_face_info_t.face_id) or a family name chosen from the font-family list (the first
       name the host font probe accepts). With no @font-face rule and no probe it is always empty. */
    char              font_used_family[64];

    /* Appended in ABI 0.46 (inherited, computed value): letter-spacing in CSS px, `normal` = 0.
       em/rem are resolved against the element's own final font-size and children inherit the px
       value. The engine already adds `letter_spacing x grapheme clusters` (trailing cluster
       included) to every text width it gets back from the host measurer; a host measurer
       MUST NOT add it again (it may read this field, e.g. to disable ligatures). Percentages
       and calc() containing them are rejected by the parser. */
    float             letter_spacing;
} aether_computed_style_t;

typedef enum {
    AETHER_Z_INDEX_AUTO = 0,
    AETHER_Z_INDEX_INTEGER = 1
} aether_z_index_kind_t;

AETHER_API aether_computed_style_t aether_computed_style_default(void);
AETHER_API aether_computed_style_t aether_computed_style_inherit_from(const aether_computed_style_t* parent);
AETHER_API void aether_computed_style_free(aether_computed_style_t* s);

/* ── DOM ───────────────────────────────────────────────────────────── */

typedef enum {
    AETHER_NODE_DOCUMENT = 0,
    AETHER_NODE_ELEMENT,
    AETHER_NODE_TEXT,
    AETHER_NODE_COMMENT
} aether_node_type_t;

typedef enum {
    AETHER_STATE_NONE     = 0,
    AETHER_STATE_HOVER    = 1 << 0,
    AETHER_STATE_ACTIVE   = 1 << 1,
    AETHER_STATE_FOCUS    = 1 << 2,
    AETHER_STATE_INVALID  = 1 << 3,
} aether_element_state_t;

/* Opaque handles */
typedef struct aether_doc_s*  aether_doc_t;
typedef struct aether_node_s* aether_node_t;

/* Document lifecycle */
AETHER_API aether_status_t aether_doc_create(aether_doc_t* out_doc);
AETHER_API void            aether_doc_destroy(aether_doc_t doc);
AETHER_API aether_status_t aether_doc_parse_html(aether_doc_t doc, const char* html);
AETHER_API int64_t         aether_doc_get_version(aether_doc_t doc);
AETHER_API aether_node_t   aether_doc_get_body(aether_doc_t doc);
AETHER_API aether_node_t   aether_doc_get_document_element(aether_doc_t doc);
/* Borrowed first connected element in current tree preorder with this exact,
   nonempty ID. Generated/layout-only nodes do not participate. Returns NULL for
   no match, NULL doc/id or empty id. Queries do not mutate the DOM or its version. */
AETHER_API aether_node_t   aether_doc_get_element_by_id(aether_doc_t doc, const char* id);

/* Node queries */
AETHER_API aether_node_type_t aether_node_get_type(aether_node_t node);
AETHER_API aether_node_t      aether_node_get_parent(aether_node_t node);
AETHER_API int32_t            aether_node_get_child_count(aether_node_t node);
AETHER_API aether_node_t      aether_node_get_child(aether_node_t node, int32_t index);
AETHER_API char*              aether_node_get_text_content(aether_node_t node);
AETHER_API int64_t            aether_node_get_style_node_id(aether_node_t node);

/* Element-specific */
/* Attribute names use ASCII A-Z -> a-z identity, including get/set/has queries.
   Enumeration returns canonical names in sorted key order. Parser duplicates
   keep the first source occurrence; explicit set replaces that value. Values
   and non-ASCII name bytes are never folded; set does not decode HTML entities.
   Get returns an owned string (empty if present-empty), or NULL if absent/invalid.
   Has tests presence, including empty or "false" values. These queries do not
   mutate attributes/version. Set does not bump document version or invalidate
   runtime style: explicitly resolve an affected subtree with its needed ancestors
   and siblings. Existing handle/string lifetimes and argument rules apply. */
AETHER_API char*           aether_element_get_tag_name(aether_node_t element);
AETHER_API char*           aether_element_get_attribute(aether_node_t element, const char* name);
AETHER_API int32_t         aether_element_get_attribute_count(aether_node_t element);
AETHER_API char*           aether_element_get_attribute_name(aether_node_t element, int32_t index);
AETHER_API char*           aether_element_get_attribute_value(aether_node_t element, int32_t index);
AETHER_API aether_status_t aether_element_set_attribute(aether_node_t element, const char* name, const char* value);
AETHER_API aether_bool_t   aether_element_has_attribute(aether_node_t element, const char* name);
AETHER_API aether_bool_t   aether_element_has_class(aether_node_t element, const char* class_name);
AETHER_API aether_bool_t   aether_element_is_required(aether_node_t element);
AETHER_API aether_bool_t   aether_element_is_disabled(aether_node_t element);
AETHER_API aether_bool_t   aether_element_is_focusable(aether_node_t element);
AETHER_API int32_t         aether_element_get_state(aether_node_t element);
AETHER_API void            aether_element_set_state(aether_node_t element, int32_t state);

/* Tree mutation */
/* Structural mutation requires live handles and an initially coherent editable
   DOM, with serialized access. NULL_ARG and INVALID_STATE rejections leave the
   tree unchanged. Both operations reject generated/layout-only endpoints and
   their descendants. Append also rejects self/ancestor insertion before detach;
   remove requires a reciprocal parent/child relationship. Valid append moves the
   child to the end, including when its parent is unchanged. These checks do not
   validate released handles, adopt document ownership, or guarantee OOM rollback. */
AETHER_API aether_status_t aether_node_append_child(aether_node_t parent, aether_node_t child);
AETHER_API aether_status_t aether_node_remove_child(aether_node_t parent, aether_node_t child);

/* ── CSS ───────────────────────────────────────────────────────────── */

typedef struct aether_stylesheet_s*  aether_stylesheet_t;
typedef struct aether_style_map_s*   aether_style_map_t;
typedef struct aether_computed_style_handle_s* aether_computed_style_handle_t;

AETHER_API aether_status_t aether_css_parse_stylesheet(const char* source, aether_stylesheet_t* out_sheet);
AETHER_API void            aether_css_stylesheet_destroy(aether_stylesheet_t sheet);

AETHER_API aether_status_t aether_css_resolve(
    aether_doc_t doc,
    aether_stylesheet_t author_sheet,
    float viewport_width,
    float viewport_height,
    aether_style_map_t* out_map);

AETHER_API void aether_style_map_destroy(aether_style_map_t map);
AETHER_API aether_computed_style_handle_t aether_style_map_get(aether_style_map_t map, aether_node_t element);

/* Flat host projection of a computed style. It never fails because a value lives in private layout state
   (intrinsic-size keywords, contextual math, order, direction, writing-mode): those lengths are reported at their
   CSS initial value (auto / 0) and layout keeps reading the exact value from the style map (LAY-01). */
AETHER_API aether_status_t aether_computed_style_copy(aether_computed_style_handle_t handle, aether_computed_style_t* out);
AETHER_API void            aether_computed_style_handle_destroy(aether_computed_style_handle_t handle);

/* ── Layout ────────────────────────────────────────────────────────── */

typedef struct {
    float width;
    float height;
    float baseline;
} aether_text_metrics_t;

typedef aether_text_metrics_t (*aether_text_measurer_fn)(
    const char* text,
    const aether_computed_style_t* style,
    float max_width,
    void* user_data);

/* Scroll state is intentionally two-dimensional.  Overflow is resolved per
   CSS axis and a host may preserve either offset independently. */
typedef struct aether_scroll_offset_s {
    float x;
    float y;
} aether_scroll_offset_t;

/* One scroll offset addressed by ordinal: the k-th scroll container in
   document order (0-based), as enumerated by the session (see
   HtmlLtrSession::set_scroll_offsets). x/y are CSS px; the session
   scales them by the viewport DPI before validation. */
typedef struct aether_scroll_container_offset_s {
    uint32_t container_ordinal;
    double x;
    double y;
} aether_scroll_container_offset_t;

typedef struct aether_scroll_metrics_s {
    float scrollable_overflow_x;
    float scrollable_overflow_y;
    float scroll_offset_x;
    float scroll_offset_y;
} aether_scroll_metrics_t;

/* Native scroll chrome geometry. The layout engine resolves this once so every
   host can use identical track/thumb hit testing and painting semantics. */
typedef struct aether_scrollbar_geometry_s {
    aether_bool_t horizontal_visible;
    aether_bool_t vertical_visible;
    aether_rectf horizontal_track;
    aether_rectf horizontal_thumb;
    aether_rectf vertical_track;
    aether_rectf vertical_thumb;
    aether_rectf corner;
} aether_scrollbar_geometry_t;

typedef aether_scroll_offset_t (*aether_scroll_offset_fn)(
    aether_node_t element,
    void* user_data);

typedef struct aether_layout_engine_s*  aether_layout_engine_t;
typedef struct aether_layout_result_s*  aether_layout_result_t;
typedef struct aether_layout_box_s*     aether_layout_box_t;

AETHER_API aether_status_t aether_layout_create(
    aether_text_measurer_fn text_measurer,
    void* text_measurer_data,
    aether_layout_engine_t* out_engine);

AETHER_API void aether_layout_destroy(aether_layout_engine_t engine);

typedef struct aether_transition_runtime_s* aether_transition_runtime_t;

/* Opt in to effective fixed-container placement for the next layout only.
   Copies active transform owners by value; runtime and previous_layout may be
   null. changed is true for a missing/legacy result or a changed effective set.
   Keep the same DOM/styles alive until layout; prepare again after replacing
   the DOM. A later prepare replaces pending scratch. Layout consumes it even
   on error. Preparation adds no borrowed runtime/map reference; the existing
   layout result lifetime still requires its layout style map to remain alive. */
AETHER_API aether_status_t aether_layout_prepare_transition_context(
    aether_layout_engine_t engine, aether_transition_runtime_t runtime,
    aether_style_map_t current_styles, aether_layout_result_t previous_layout,
    aether_bool_t* out_changed);

AETHER_API aether_status_t aether_layout_layout(
    aether_layout_engine_t engine,
    aether_doc_t doc,
    aether_style_map_t styles,
    float viewport_width,
    float viewport_height,
    aether_scroll_offset_fn scroll_fn,
    void* scroll_data,
    aether_layout_result_t* out_result);

AETHER_API void aether_layout_result_destroy(aether_layout_result_t result);

AETHER_API aether_layout_box_t aether_layout_result_get_root(aether_layout_result_t result);
// Returns null for an element without a generated box (including admitted display:contents).
AETHER_API aether_layout_box_t aether_layout_result_find_primary_box(aether_layout_result_t result, aether_node_t element);
/* Inline box fragments (ABI 0.49, AETHER_CAPABILITY_INLINE_FRAGMENTS). A non-atomic inline element (span, a, code, ..., and <br>) has no layout box:
   the engine flattens its text into text boxes of the block. For hosts that opted in (aether_layout_set_text_measure_options with
   NORMAL_LINE_HEIGHT_NEGATIVE | INLINE_FRAGMENTS) the result also keeps what Blink keeps for such an element: one rectangle per line, the quads of
   Element::getClientRects() (core/layout/layout_inline.cc:404-475). A boxed inline (decoration, padding, margin, an atomic child, a child with another
   font / vertical-align / margin) is the font content box of ITS font (rounded ascent + descent, never the line-height) widened by its vertical border +
   padding (core/layout/inline/inline_box_state.cc:527-583), horizontally the span of its first and last leaf widened by its own and the nested boxes'
   margin / border / padding (:905-985); a culled inline is the union of its children; the collapsible space at the end of a line takes no room
   (inline/line_breaker.cc:2650-2700); a <br> is a zero-width rectangle of the enclosing font. getBoundingClientRect() is the fold of the rectangles with
   gfx::RectF::Union (an empty rectangle is replaced by the next one and ignored otherwise: ui/gfx/geometry/rect_f.cc:135-144,
   core/dom/element.cc:3642-3668). Rectangles are in the coordinate space of the layout boxes and are resolved when read, so they follow every later shift of the
   block's children (centring, table cells, flex / grid items). Nothing is published for an element that contains a block, for an empty box without any
   content on a line, for an atomic inline / replaced element (use its layout box), or by a host that did not opt in: the count is then 0.
   `size` of the out struct must be at least sizeof(aether_inline_fragment_t). border / padding are sliced like `box-decoration-break: slice`: the
   start side only in the first fragment, the end side only in the last. `flags`: AETHER_INLINE_FRAGMENT_*. `line` is the line index inside the inline run. */
#define AETHER_INLINE_FRAGMENT_FIRST 1u    /* first fragment of the element: it carries the start edge */
#define AETHER_INLINE_FRAGMENT_LAST 2u     /* last fragment of the element: it carries the end edge */
#define AETHER_INLINE_FRAGMENT_BOXED 4u    /* Blink creates a box fragment for the element; otherwise the rectangle is the union of its children */
#define AETHER_INLINE_FRAGMENT_BR 8u       /* the control item of a <br> */
typedef struct aether_inline_fragment_s {
    uint32_t size;
    aether_rectf border_box;
    aether_thicknessf border;
    aether_thicknessf padding;
    uint32_t flags;
    uint32_t line;
} aether_inline_fragment_t;
AETHER_API int32_t aether_layout_result_get_inline_fragment_count(aether_layout_result_t result, aether_node_t element);
AETHER_API aether_status_t aether_layout_result_get_inline_fragment(aether_layout_result_t result, aether_node_t element, int32_t index, aether_inline_fragment_t* out);
/* DOM hit queries use each eligible owner's BorderBox (border, padding and
   content), excluding margins. Rect edges remain inclusive. Descendants may
   extend beyond an overflow-visible ancestor. Points are logical input
   coordinates without implicit viewport rejection or clamping; outside boxes
   remain queryable subject to the existing clips. The first query uses snapshot
   styles without dynamic scroll offsets; the second adds the offsets callback;
   the third uses current styles with per-box snapshot fallback and offsets. */
AETHER_API aether_node_t       aether_layout_result_hit_test(aether_layout_result_t result, float x, float y);
AETHER_API aether_node_t       aether_layout_result_hit_test_with_scroll_offsets(
    aether_layout_result_t result, float x, float y,
    aether_scroll_offset_fn offsets, void* user_data);
AETHER_API aether_node_t       aether_layout_result_hit_test_with_styles_and_scroll_offsets(
    aether_layout_result_t result, aether_style_map_t styles, float x, float y,
    aether_scroll_offset_fn offsets, void* user_data);
/* Frontmost eligible input contribution in reverse local paint order.
   Points use the DOM queries' logical coordinate domain without viewport clamping.
   CONTENT is the owner's BorderBox contribution, including border/padding and
   excluding margins, with inclusive rect edges. Own scrollbar chrome has its
   separate regions and precedes children, which precede own CONTENT. Chrome
   uses snapshot geometry; current_styles optionally updates input eligibility and
   child order. Without offsets, snapshot scroll offsets are used (unlike the
   older DOM hit queries). With offsets, live offsets are clamped to the snapshot
   scroll ranges. Clips are rectangular; transforms are not inverted.
   result/out_part/out_owner are required. Every non-null output is initialized
   to NONE/null even on error. A valid miss returns OK/NONE/null. The owner is
   borrowed for the layout/document lifetime and may be a generated node. */
typedef int32_t aether_input_hit_part_t;
#define AETHER_INPUT_HIT_NONE             0
#define AETHER_INPUT_HIT_CONTENT          1
#define AETHER_INPUT_HIT_HORIZONTAL_THUMB 2
#define AETHER_INPUT_HIT_VERTICAL_THUMB   3
#define AETHER_INPUT_HIT_HORIZONTAL_TRACK 4
#define AETHER_INPUT_HIT_VERTICAL_TRACK   5
#define AETHER_INPUT_HIT_SCROLLBAR_CORNER 6
AETHER_API aether_status_t aether_layout_result_hit_test_input(
    aether_layout_result_t result, aether_style_map_t current_styles, float x, float y,
    aether_scroll_offset_fn offsets, void* user_data,
    aether_input_hit_part_t* out_part, aether_node_t* out_owner);
AETHER_API int32_t             aether_layout_result_get_paint_order_count(aether_layout_result_t result);
AETHER_API aether_layout_box_t aether_layout_result_get_paint_order_box(aether_layout_result_t result, int32_t index);
/* CSS Overflow 3.3: the viewport's used overflow, propagated from the root
   (or its first body child). The managed host uses these for the root box's
   scroll-container semantics; the root's own style keeps its used value. */
AETHER_API int32_t             aether_layout_result_get_viewport_overflow_x(aether_layout_result_t result);
AETHER_API int32_t             aether_layout_result_get_viewport_overflow_y(aether_layout_result_t result);

/* LayoutBox queries */
AETHER_API int32_t         aether_layout_box_get_kind(aether_layout_box_t box);
AETHER_API float           aether_layout_box_get_x(aether_layout_box_t box);
AETHER_API float           aether_layout_box_get_y(aether_layout_box_t box);
AETHER_API float           aether_layout_box_get_width(aether_layout_box_t box);
AETHER_API float           aether_layout_box_get_height(aether_layout_box_t box);
AETHER_API aether_rectf    aether_layout_box_get_margin_box(aether_layout_box_t box);
AETHER_API aether_rectf    aether_layout_box_get_border_box(aether_layout_box_t box);
AETHER_API aether_rectf    aether_layout_box_get_padding_box(aether_layout_box_t box);
AETHER_API aether_rectf    aether_layout_box_get_content_box(aether_layout_box_t box);
AETHER_API aether_bool_t   aether_layout_box_is_atomic(aether_layout_box_t box);
AETHER_API char*           aether_layout_box_get_text(aether_layout_box_t box);
AETHER_API aether_scroll_metrics_t aether_layout_box_get_scroll_metrics(aether_layout_box_t box);
AETHER_API aether_scrollbar_geometry_t aether_layout_box_get_scrollbar_geometry(aether_layout_box_t box);
AETHER_API aether_scrollbar_geometry_t aether_layout_box_get_scrollbar_geometry_at_offset(
    aether_layout_box_t box,
    aether_scroll_offset_t offset);
AETHER_API float           aether_layout_box_get_scrollable_overflow_x(aether_layout_box_t box);
AETHER_API float           aether_layout_box_get_scrollable_overflow_y(aether_layout_box_t box);
AETHER_API float           aether_layout_box_get_scroll_offset_x(aether_layout_box_t box);
AETHER_API float           aether_layout_box_get_scroll_offset_y(aether_layout_box_t box);
AETHER_API aether_node_t   aether_layout_box_get_element(aether_layout_box_t box);
AETHER_API int32_t         aether_layout_box_get_child_count(aether_layout_box_t box);
AETHER_API aether_layout_box_t aether_layout_box_get_child(aether_layout_box_t box, int32_t index);

/* ── Rendering (DisplayList) ───────────────────────────────────────── */

typedef enum {
    AETHER_PAINT_FILL_ROUNDED_RECT = 0,
    AETHER_PAINT_DRAW_BOX_SHADOW,
    AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT,
    AETHER_PAINT_STROKE_ROUNDED_RECT,
    AETHER_PAINT_DRAW_TEXT,
    AETHER_PAINT_DRAW_TEXT_GRADIENT,
    AETHER_PAINT_PUSH_CLIP,
    AETHER_PAINT_POP_CLIP,
    AETHER_PAINT_FILL_BORDER_SIDE,
    AETHER_PAINT_DRAW_TEXT_SHADOW,
    AETHER_PAINT_DRAW_BACKGROUND_IMAGE,
    AETHER_PAINT_APPLY_BACKDROP_FILTER,
    AETHER_PAINT_PUSH_TRANSFORM,
    AETHER_PAINT_POP_TRANSFORM,
    /* Dynamic retained-composition scope. Bindings resolve this stable id
       against their live scroll state; no layout pointer crosses the ABI. */
    AETHER_PAINT_PUSH_SCROLL_OFFSET,
    AETHER_PAINT_POP_SCROLL_OFFSET,
    AETHER_PAINT_DRAW_SCROLLBAR_CHROME,
    /* Retained-paint metadata. Bindings use these brackets to replace and
       damage only the paint subtree whose computed style changed. Renderers
       must not paint them. */
    AETHER_PAINT_BEGIN_PAINT_CHUNK,
    AETHER_PAINT_END_PAINT_CHUNK,
    /* ABI 0.52, only from a builder with aether_display_list_builder_set_opacity_groups
       enabled: the commands between BEGIN and END (same group_id) are painted into a
       transparent layer that is then composited with `opacity` (CSS opacity on an
       element). Groups nest (parent_id is the enclosing group, 0 at the top), ids grow
       within a list, and inside a group the commands carry no opacity of that element. */
    AETHER_PAINT_BEGIN_OPACITY_GROUP,
    AETHER_PAINT_END_OPACITY_GROUP,
} aether_paint_command_tag_t;

typedef struct {
    aether_paint_command_tag_t tag;
    union {
        struct { aether_rectf rect; aether_corner_radii radii; aether_color_rgba color; } fill_rounded_rect;
        struct { aether_rectf rect; aether_corner_radii radii; aether_shadow shadow; } draw_box_shadow;
        /* rect is the painted area; gradient_rect owns the 0%-100% gradient coordinate system.
           They differ for clipped/repeated CSS gradient tiles. */
        struct { aether_rectf rect; aether_corner_radii radii; aether_rectf gradient_rect; aether_linear_gradient gradient; float opacity; } fill_rounded_rect_gradient;
        struct { aether_rectf rect; aether_corner_radii radii; float stroke_width; aether_color_rgba color; } stroke_rounded_rect;
        struct { char* text; aether_rectf rect; char font_family[64]; float font_size; int32_t font_weight; int32_t text_align; aether_color_rgba color; aether_bool_t wrap; float letter_spacing; /* ABI 0.46, px, added after every cluster */
                 int32_t font_style; /* ABI 0.51, AETHER_FONT_FACE_STYLE_*; 0 = normal */ aether_text_decoration decoration; /* ABI 0.51 */ } draw_text;
        struct { char* text; aether_rectf rect; char font_family[64]; float font_size; int32_t font_weight; int32_t text_align; aether_linear_gradient gradient; float opacity; float letter_spacing; /* ABI 0.46 */
                 int32_t font_style; aether_text_decoration decoration; /* ABI 0.51, como draw_text */ } draw_text_gradient;
        struct { char* text; aether_rectf rect; char font_family[64]; float font_size; int32_t font_weight; int32_t text_align; aether_shadow shadow; aether_bool_t wrap; float letter_spacing; /* ABI 0.46 */
                 int32_t font_style; aether_text_decoration decoration; /* ABI 0.51: la sombra se pinta con la misma forma y decoracion que su texto, en el color de la sombra */ } draw_text_shadow;
        struct { aether_rectf rect; aether_corner_radii radii; } push_clip;
        struct { aether_rectf outer_rect; aether_corner_radii outer_radii;
                 aether_rectf inner_rect; aether_corner_radii inner_radii;
                 int32_t side; int32_t style; aether_color_rgba color; } fill_border_side;
        struct { char* source; aether_rectf paint_rect; aether_css_length position_x; aether_css_length position_y;
                 int32_t size_kind; aether_css_length size_x; aether_css_length size_y;
                 int32_t repeat_x; int32_t repeat_y; float opacity;
                 aether_rectf source_rect; aether_rectf destination_rect;
                 aether_bool_t has_resolved_geometry; } draw_background_image;
        struct { aether_rectf rect; aether_corner_radii radii;
                 aether_backdrop_filter_list filters; } apply_backdrop_filter;
        struct { aether_transform_matrix matrix; } push_transform;
        struct { int64_t scroll_container_id; } push_scroll_offset;
        struct { int64_t scroll_container_id; } draw_scrollbar_chrome;
        struct { int64_t style_node_id; } paint_chunk;
        struct { uint64_t group_id; uint64_t parent_id; float opacity; } opacity_group; /* ABI 0.52 */
    } data;
} aether_paint_command_t;

/* Returns sizeof(aether_paint_command_t) for the loaded native library.
   FFI consumers must use this instead of hard-coding a command-buffer size. */
AETHER_API size_t aether_paint_command_size(void);

typedef struct aether_display_list_s*          aether_display_list_t;

/* Synchronous resolved-display-list raster API. Not complete HTML/CSS rendering:
 * public lists do not retain every native metadata item (opacity groups only when the
 * builder enabled them with aether_display_list_builder_set_opacity_groups, ABI 0.52).
 * Text/resources and unsupported commands fail atomically. Color alpha is supported.
 * Owner-thread only, including destroy. Caller keeps list immutable during render.
 * Arbitrary/stale handles and concurrent destroy are caller errors. DPI is fixed 1,
 * except on surfaces created by aether_surface_create_scaled, which carry DPI 1, 1.25, 1.5 or 2.
 * Dimensions: 0..8192 and width*height*4 <= 64 MiB (per-frame, not total memory).
 * A zero dimension suspends rendering. Resize preserves the old confirmed frame.
 */
typedef struct aether_surface_s* aether_surface_t;
#define AETHER_PIXEL_FORMAT_BGRA8_PREMULTIPLIED 1u
typedef struct {
    uint32_t struct_size;
    int32_t width, height;
    uint32_t format;
    uint64_t stride, byte_count, sequence;
} aether_surface_frame_info;
AETHER_API size_t aether_surface_frame_info_size(void);
AETHER_API aether_status_t aether_surface_create(int32_t width, int32_t height, aether_surface_t* out_surface);
/* Como aether_surface_create(), pero el viewport es CSS y la escala es
 * scale_quarters (4 = escala 1, 5 = escala 1.25, 6 = escala 1.5,
 * 8 = escala 2, mismo vocabulario que el visual-compare). Dimensiones
 * fisicas = half-up(CSS x quarters / 4).
 * Cualquier otro quarters -> AETHER_ERROR_INVALID_ARGUMENT. Las
 * dimensiones fisicas siguen la misma regla que create() (0..8192 por
 * eje, width*height*4 <= 64 MiB). El render html-ltr exige ademas
 * fisico <= 2048 por eje (gate D2, sin cambio). */
AETHER_API aether_status_t aether_surface_create_scaled(int32_t css_width, int32_t css_height, uint32_t scale_quarters, aether_surface_t* out_surface);
AETHER_API aether_status_t aether_surface_destroy(aether_surface_t surface);
AETHER_API aether_status_t aether_surface_resize(aether_surface_t surface, int32_t width, int32_t height);
AETHER_API aether_status_t aether_surface_render(aether_surface_t surface, aether_display_list_t list);

/* Strict one-shot native HTML card profile. Not general browser HTML/CSS.
   Inputs remain stable until return and may be released immediately afterwards.
   All failures preserve the confirmed frame. Profile 1 has permanent limitations.
   Body solid background propagates to the viewport; html has no painted box.
   Fixed viewport clipping does not enable authored overflow or scrolling. */
#define AETHER_HTML_LTR_PROFILE_1 1u
/* Static semantic controls; no editing, events, focus or accessibility. */
#define AETHER_HTML_LTR_PROFILE_STATIC_CONTROLS_2 2u
#define AETHER_HTML_LTR_TYPOGRAPHY_INCOMPLETE 1u
#define AETHER_HTML_LTR_CSS_COVERAGE_INCOMPLETE 2u
#define AETHER_HTML_LTR_INTERACTION_UNSUPPORTED 4u
#define AETHER_HTML_LTR_ACCESSIBILITY_UNSUPPORTED 8u
/* Imagen de entrada para render_html_ltr (ciclo 02): la clave `source` debe
 * coincidir con el url('...') del CSS; los bytes son PNG/JPEG/GIF. Solo se
 * leen con struct_size del tamaño nuevo (72); con tamaño v1 (56) se ignoran. */
typedef struct {
    const char* source;
    const uint8_t* bytes;
    size_t byte_count;
} aether_html_ltr_image_v1;
typedef struct aether_html_ltr_options_s {
    uint32_t struct_size;
    uint32_t profile;
    const uint8_t* regular_font;
    size_t regular_font_size;
    const uint8_t* bold_font;
    size_t bold_font_size;
    uint32_t reserved[4];
    const aether_html_ltr_image_v1* images;
    size_t image_count;
} aether_html_ltr_options;
AETHER_API size_t aether_html_ltr_options_size(void);
AETHER_API uint32_t aether_html_ltr_profile_limitations(uint32_t profile);
AETHER_API aether_status_t aether_surface_render_html_ltr(
    aether_surface_t surface, const char* html, size_t html_length,
    const aether_html_ltr_options* options);

/* As aether_surface_render_html_ltr(), but with scroll offsets for the
   scroll containers of the page, addressed by ordinal (see
   aether_scroll_container_offset_t). scrolls may be NULL iff
   scroll_count is 0. An out-of-range ordinal is INVALID_STATE; a
   duplicate ordinal is INVALID_ARGUMENT; any other scroll rejection
   (out of range, NaN, not exactly float-representable) is INVALID_STATE
   from the display-list builder. */
AETHER_API aether_status_t aether_surface_render_html_ltr_with_scroll(
    aether_surface_t surface, const char* html, size_t html_length,
    const aether_html_ltr_options* options,
    const aether_scroll_container_offset_t* scrolls, size_t scroll_count);

/* Set struct_size to sizeof(info), exact match required. NULL/0 destination queries.
 * BGRA8 premultiplied, top-down, stride=width*4. No borrowed storage is returned.
 * Short buffer: metadata returned, no pixels written. Other errors leave info intact.
 * Sufficient buffer: exactly byte_count bytes written; tail untouched. Info and pixels
 * must not overlap. A temporary owning copy is made even for queries: OOM is possible.
 * First copy before a successful render returns NO_FRAME. Success increments sequence
 * once; resize/copy/failure do not. No cancellation, callbacks or public workers.
 */
AETHER_API aether_status_t aether_surface_copy_frame(aether_surface_t surface,
    aether_surface_frame_info* info, uint8_t* destination, size_t capacity);

typedef struct aether_display_list_builder_s*  aether_display_list_builder_t;

typedef aether_bool_t (*aether_image_dimensions_fn)(const char* source, aether_sizef* out_size, void* user_data);

AETHER_API aether_status_t aether_display_list_builder_create(
    aether_text_measurer_fn text_measurer,
    void* text_measurer_data,
    aether_display_list_builder_t* out_builder);

AETHER_API void aether_display_list_builder_destroy(aether_display_list_builder_t builder);
/* ABI 0.52. Off by default: CSS opacity is multiplied into each command, as before.
   On: an element with opacity below 1 brackets its paint (and its descendants') with
   AETHER_PAINT_BEGIN/END_OPACITY_GROUP and its commands carry no opacity of it; groups
   nest at most 8 deep (deeper opacity is folded into the commands). Consumers must
   paint the group as a layer. Applies to the next builds of this builder. */
AETHER_API aether_status_t aether_display_list_builder_set_opacity_groups(
    aether_display_list_builder_t builder, aether_bool_t enabled);
AETHER_API void aether_display_list_builder_set_image_dimensions_callback(
    aether_display_list_builder_t builder, aether_image_dimensions_fn callback, void* user_data);

AETHER_API aether_status_t aether_display_list_build(
    aether_display_list_builder_t builder,
    aether_layout_result_t layout,
    aether_node_t focused_element,
    aether_display_list_t* out_list);

AETHER_API aether_status_t aether_display_list_build_with_styles(
    aether_display_list_builder_t builder,
    aether_layout_result_t layout,
    aether_style_map_t current_styles,
    aether_node_t focused_element,
    aether_display_list_t* out_list);

AETHER_API aether_status_t aether_display_list_build_node_with_styles(
    aether_display_list_builder_t builder,
    aether_layout_result_t layout,
    aether_style_map_t current_styles,
    aether_node_t element,
    aether_node_t focused_element,
    aether_display_list_t* out_list);

AETHER_API void aether_display_list_destroy(aether_display_list_t list);
/* ABI 0.55: a list made by the host from its own commands (same layout and tags
   as aether_display_list_get_command returns), for a renderer that takes a list,
   such as aether_gpu_surface_render. Everything is deep-copied (texts, gradient
   stops, image sources, backdrop filters); the caller keeps ownership of its
   commands. Text commands need a text, background images a source; gradients
   take 0-4096 stops and backdrop filter lists 0-64 items. At most
   AETHER_DISPLAY_LIST_CREATE_MAX_COMMANDS commands. Destroy with
   aether_display_list_destroy. */
#define AETHER_DISPLAY_LIST_CREATE_MAX_COMMANDS 1048576u
AETHER_API aether_status_t aether_display_list_create(const aether_paint_command_t* commands, size_t count,
    aether_display_list_t* out_list);
AETHER_API int32_t aether_display_list_get_count(aether_display_list_t list);
AETHER_API aether_status_t aether_display_list_get_command(aether_display_list_t list, int32_t index, aether_paint_command_t* out_cmd);

AETHER_API void aether_paint_command_free(aether_paint_command_t* cmd);

/* ── Images ──────────────────────────────────────────────────────────── */

/* Decodes arbitrary image bytes (PNG, JPEG, GIF, BMP, ...) into the engine's
   canonical pixel format: contiguous BGRA8 pixels with premultiplied alpha, in
   top-to-bottom rows, using Width * 4 bytes per row. The returned buffer is
   owned by the caller and must be released with aether_image_pixels_free. */
AETHER_API aether_status_t aether_image_decode(const uint8_t* bytes, size_t byte_count,
                                               int32_t* out_width, int32_t* out_height,
                                               uint8_t** out_pixels);
AETHER_API void          aether_image_pixels_free(uint8_t* pixels);

/* -- Render planning -------------------------------------------------------
 *
 * Bindings own platform rendering backends, but the engine owns the policy
 * that maps CSS/style/layout invalidation into the next frame's required work.
 * Keep this decision here so each binding does not reimplement it.
 */

typedef enum {
    AETHER_STYLE_IMPACT_NONE        = 0,
    AETHER_STYLE_IMPACT_LAYOUT      = 1 << 0,
    AETHER_STYLE_IMPACT_PAINT       = 1 << 1,
    AETHER_STYLE_IMPACT_HITTEST     = 1 << 2,
    AETHER_STYLE_IMPACT_COMPOSITE   = 1 << 3,
    AETHER_STYLE_IMPACT_TEXT_LAYOUT = 1 << 4,
    AETHER_STYLE_IMPACT_CURSOR      = 1 << 5,
    AETHER_STYLE_IMPACT_INHERITED   = 1 << 6
} aether_style_impact_public_t;

typedef enum {
    AETHER_VISUAL_INVALIDATION_NONE         = 0,
    AETHER_VISUAL_INVALIDATION_STYLE        = 1 << 0,
    AETHER_VISUAL_INVALIDATION_LAYOUT       = 1 << 1,
    AETHER_VISUAL_INVALIDATION_DISPLAY_LIST = 1 << 2,
    AETHER_VISUAL_INVALIDATION_PAINT_CHUNKS = 1 << 3,
    AETHER_VISUAL_INVALIDATION_SCROLL       = 1 << 4
} aether_visual_invalidation_t;

typedef struct {
    uint32_t invalidation;
    aether_bool_t markup_dirty;
    aether_bool_t has_pending_pointer_move;
    aether_bool_t display_list_available;
    aether_bool_t display_list_contains_patched_chunks;
    aether_bool_t renderer_supports_incremental;
} aether_render_plan_input_t;

typedef struct {
    uint32_t normalized_invalidation;
    aether_bool_t requires_style;
    aether_bool_t requires_layout;
    aether_bool_t requires_display_list;
    aether_bool_t requires_paint_chunks;
    aether_bool_t pointer_only_render;
    aether_bool_t scroll_only_render;
    aether_bool_t allow_incremental_render;
    aether_bool_t use_scroll_composition;
} aether_render_plan_t;

AETHER_API uint32_t aether_visual_invalidation_from_style_impact(uint32_t impact);
AETHER_API uint32_t aether_visual_invalidation_for_scroll(aether_bool_t display_list_contains_patched_chunks);
AETHER_API aether_status_t aether_render_plan_evaluate(
    const aether_render_plan_input_t* input,
    aether_render_plan_t* out_plan);

/* ── Full StyleRuntime (Phase 6) ──────────────────────────────────── */

typedef struct {
    aether_bool_t throw_on_invalid;
    aether_bool_t enforce_thread_affinity;
    int32_t       max_variable_depth;
    int32_t       max_variable_expansion_length;
} aether_style_runtime_options_t;

typedef struct {
    float viewport_width;
    float viewport_height;
    float dpi_scale;
    float root_font_size;
    int32_t color_scheme;
    int32_t pointer_accuracy;
    int32_t motion_preference;
} aether_style_environment_t;

/* Diagnostics callback: invoked by native StyleRuntimeBridge when a CSS property
   is parsed correctly but cannot be rendered by the current engine (e.g. inset
   box-shadow, position: absolute, transform). The callback fires on the native
   stack; all string pointers are borrowed and valid only for the callback's
   duration, so consumers that retain them must copy their contents. */
typedef void (*aether_style_diagnostic_fn)(
    const char* code,
    const char* property,
    const char* value,
    const char* message,
    void* user_data);

typedef struct aether_style_runtime_s* aether_style_runtime_t;
typedef struct aether_style_update_s*  aether_style_update_t;

AETHER_API aether_status_t aether_style_runtime_create(
    const aether_style_runtime_options_t* options,
    const aether_style_environment_t* environment,
    aether_style_diagnostic_fn diagnostics_callback,
    void* diagnostics_user_data,
    aether_style_runtime_t* out_runtime);

AETHER_API void aether_style_runtime_set_diagnostics_callback(
    aether_style_runtime_t runtime,
    aether_style_diagnostic_fn callback,
    void* user_data);

AETHER_API void aether_style_runtime_destroy(aether_style_runtime_t runtime);

/* Returns the engine's baked-in UA stylesheet text. The returned pointer is a
   static literal valid for the process lifetime; the caller must not free it.
   AetherUI ships no implicit UA sheet — the host decides when to apply these
   defaults by adding them at the engine-defaults layer (layer 0). */
AETHER_API const char* aether_style_runtime_defaults_css(void);

/* Add diagnostics run synchronously, in order, after this call's transaction has
   committed or been discarded. Successful outputs are written before callbacks.
   The callback and user_data registered at entry serve the whole batch; changing
   registration affects new calls (including nested adds), not this batch. Keep
   captured callback/user_data valid until the active call returns. Nested adds
   receive later global rule positions. Explicit callback mutations survive even
   if this add failed, or may remove this add's successful sheet. This does not
   authorize destroying an active runtime or general reentrancy during resolve. */
AETHER_API aether_status_t aether_style_runtime_add_stylesheet(
    aether_style_runtime_t runtime,
    const char* source,
    int32_t layer,
    const char* source_name,
    int64_t* out_handle,
    int32_t* out_rule_count);

AETHER_API aether_bool_t aether_style_runtime_remove_stylesheet(
    aether_style_runtime_t runtime,
    int64_t sheet_handle);

AETHER_API int32_t aether_style_runtime_resolve_subtree(
    aether_style_runtime_t runtime,
    aether_node_t root,
    aether_style_update_t** out_updates);

AETHER_API int32_t aether_style_runtime_resolve_state_changes(
    aether_style_runtime_t runtime,
    aether_node_t root,
    const aether_node_t* changed_nodes,
    int32_t changed_count,
    aether_style_update_t** out_updates);

AETHER_API aether_status_t aether_style_runtime_get_update(
    aether_style_update_t update,
    aether_node_t* out_node,
    aether_computed_style_handle_t* out_current,
    uint32_t* out_impact);

AETHER_API void aether_style_updates_free(aether_style_update_t* updates, int32_t count);

AETHER_API int32_t aether_style_runtime_set_environment(
    aether_style_runtime_t runtime,
    const aether_style_environment_t* env,
    aether_node_t root,
    aether_style_update_t** out_updates);

/* Style values in the returned map borrow storage from the runtime. Dispose the map first. */
AETHER_API aether_status_t aether_style_runtime_create_resolved_style_map(
    aether_style_runtime_t runtime,
    aether_doc_t doc,
    aether_style_map_t* out_map);

AETHER_API aether_status_t aether_style_runtime_update_resolved_style_map(
    aether_style_runtime_t runtime,
    aether_style_map_t map,
    const aether_node_t* nodes,
    int32_t node_count);

AETHER_API void aether_style_runtime_clear_cache(aether_style_runtime_t runtime);

/* ── @font-face (ABI 0.42, AETHER_CAPABILITY_FONT_FACES) ──────────────
 * The engine parses @font-face rules into a face table and selects the face for a computed
 * font-family/weight/style (CSS Fonts 4). It never reads font bytes: the host enumerates the table,
 * loads the first supported src of each face, registers it under the token "@aether-face:<face_id>"
 * and reports the result with aether_style_runtime_font_face_set_state. Text of an element uses
 * aether_computed_style_t.font_used_family.
 *
 * Face ids are allocated from a monotonic per-runtime counter and are never reused, so they stay
 * valid across stylesheet additions and removals. The table lists the faces currently in effect in
 * cascade order (@media conditions are evaluated against the runtime environment; later faces win
 * ties). aether_style_runtime_font_face_table_version changes whenever the set of effective faces
 * changes. Strings returned by get/get_src stay valid while the stylesheet that declared the face
 * lives. Owner thread only; none of these calls re-enters the runtime or calls back, except the
 * probe, which is invoked synchronously from resolve and must not call into the runtime.
 *
 * set_state invalidates computed styles exactly like add_stylesheet (cached node states are
 * dropped, the next resolve is a full resolve): set the state of every face, then resolve once. */
#define AETHER_FONT_FACE_STATE_UNAVAILABLE 0u  /* not loaded yet (initial) */
#define AETHER_FONT_FACE_STATE_LOADED      1u
#define AETHER_FONT_FACE_STATE_FAILED      2u
#define AETHER_FONT_FACE_STYLE_NORMAL      0
#define AETHER_FONT_FACE_STYLE_ITALIC      1
#define AETHER_FONT_FACE_STYLE_OBLIQUE     2
#define AETHER_FONT_FACE_SRC_URL           0   /* url(...), as written; the host resolves it */
#define AETHER_FONT_FACE_SRC_LOCAL         1   /* local(name): recorded, never loaded by the engine */

typedef struct {
    uint32_t    struct_size;     /* in: sizeof(aether_font_face_info_t) */
    uint32_t    face_id;
    const char* family;          /* as declared */
    int32_t     weight_lo, weight_hi; /* font-weight descriptor, 1..1000 (a single value has lo == hi) */
    int32_t     style;           /* AETHER_FONT_FACE_STYLE_* */
    uint32_t    src_count;
    uint32_t    state;           /* AETHER_FONT_FACE_STATE_* */
    const char* unicode_range;   /* canonical text, or NULL when none (stored, not applied by layout) */
} aether_font_face_info_t;

typedef struct {
    uint32_t    struct_size;     /* in: sizeof(aether_font_face_src_t) */
    int32_t     kind;            /* AETHER_FONT_FACE_SRC_* */
    const char* url_or_name;
    const char* format;          /* lowercase format() hint, or NULL */
    int32_t     supported;       /* 1 = ttf/otf the host may load; woff/woff2/svg/eot and local() are 0 */
} aether_font_face_src_t;

AETHER_API uint32_t        aether_style_runtime_font_face_table_version(aether_style_runtime_t runtime);
AETHER_API uint32_t        aether_style_runtime_font_face_count(aether_style_runtime_t runtime);
AETHER_API aether_status_t aether_style_runtime_font_face_get(
    aether_style_runtime_t runtime, uint32_t index, aether_font_face_info_t* out_info);
AETHER_API aether_status_t aether_style_runtime_font_face_get_src(
    aether_style_runtime_t runtime, uint32_t index, uint32_t src_index, aether_font_face_src_t* out_src);
/* state: AETHER_FONT_FACE_STATE_LOADED or _FAILED (or _UNAVAILABLE to reset). An unchanged state is a no-op. */
AETHER_API aether_status_t aether_style_runtime_font_face_set_state(
    aether_style_runtime_t runtime, uint32_t face_id, uint32_t state);

/* Host font probe: is this family usable by the host? Asked, in font-family order, about every name
   that is not an @font-face family, including generic keywords (system-ui, monospace ...); the host
   answers false for names it cannot resolve (ui-* on Windows). Without a probe the first name that is
   not an @font-face family ends the walk. Installing or replacing the probe invalidates computed
   styles like set_state (answers are cached per probe installation). */
typedef aether_bool_t (*aether_font_probe_fn)(const char* family_utf8, void* user_data);
AETHER_API void aether_style_runtime_set_font_probe(
    aether_style_runtime_t runtime, aether_font_probe_fn probe, void* user_data);

/* Native bounded interaction v1. Independent of surfaces and one-shot profiles.
 * Owner-thread only; no callbacks/reentry. Values are private (no getter).
 * The 256 MiB limit covers instrumented interaction storage only. DOM/style/
 * layout and inherited backend allocations are not exhaustively accounted;
 * this is NOT a total session/process/RSS memory guarantee.
 */
typedef struct aether_interaction_s* aether_interaction_t;
#define AETHER_INTERACTION_CONTROL_TEXT 1u
#define AETHER_INTERACTION_CONTROL_PASSWORD 2u
#define AETHER_INTERACTION_CONTROL_BUTTON 3u
#define AETHER_INTERACTION_POINTER_DOWN 1u
#define AETHER_INTERACTION_POINTER_UP 2u
#define AETHER_INTERACTION_POINTER_CANCEL 3u
#define AETHER_INTERACTION_KEY_DOWN 4u
#define AETHER_INTERACTION_KEY_UP 5u
#define AETHER_INTERACTION_TEXT 6u
#define AETHER_INTERACTION_BLUR 7u
#define AETHER_INTERACTION_KEY_NONE 0u
#define AETHER_INTERACTION_KEY_TAB 1u
#define AETHER_INTERACTION_KEY_ENTER 2u
#define AETHER_INTERACTION_KEY_SPACE 3u
#define AETHER_INTERACTION_KEY_BACKSPACE 4u
#define AETHER_INTERACTION_MOD_SHIFT 1u
#define AETHER_INTERACTION_ARM_NONE 0u
#define AETHER_INTERACTION_ARM_POINTER 1u
#define AETHER_INTERACTION_ARM_SPACE 2u
#define AETHER_INTERACTION_ENTER_DOWN 1u
#define AETHER_INTERACTION_SPACE_DOWN 2u

typedef struct aether_interaction_options_v1 {
    uint32_t struct_size;
    uint32_t flags;
    const uint8_t* regular_font;
    size_t regular_font_size;
    const uint8_t* bold_font;
    size_t bold_font_size;
    uint32_t reserved[4];
} aether_interaction_options_v1;
typedef struct aether_interaction_control_info_v1 {
    uint32_t struct_size;
    uint32_t control_id;
    uint32_t kind;
    uint32_t reserved[4];
} aether_interaction_control_info_v1;
typedef struct aether_interaction_event_v1 {
    uint32_t struct_size;
    uint32_t kind;
    uint32_t key;
    uint32_t modifiers;
    float x;
    float y;
    const uint8_t* text;
    size_t text_length;
    uint32_t reserved[4];
} aether_interaction_event_v1;
typedef struct aether_interaction_result_v1 {
    uint32_t struct_size;
    uint32_t changed;
    uint64_t state_version;
    uint32_t activated_control_id;
    uint32_t reserved[4];
} aether_interaction_result_v1;
typedef struct aether_interaction_state_v1 {
    uint32_t struct_size;
    int32_t width;
    int32_t height;
    uint32_t focus_id;
    uint32_t arm_kind;
    uint32_t arm_id;
    uint32_t keys_down;
    uint32_t pointer_primary_down;
    uint64_t state_version;
    uint64_t frame_version;
    uint64_t sequence;
    uint32_t reserved[4];
} aether_interaction_state_v1;
typedef struct aether_interaction_frame_info_v1 {
    uint32_t struct_size;
    int32_t width;
    int32_t height;
    uint32_t format;
    uint64_t stride;
    uint64_t byte_count;
    uint64_t sequence;
    uint64_t state_version;
    uint32_t reserved[4];
} aether_interaction_frame_info_v1;

AETHER_API size_t aether_interaction_options_v1_size(void);
AETHER_API size_t aether_interaction_control_info_v1_size(void);
AETHER_API size_t aether_interaction_event_v1_size(void);
AETHER_API size_t aether_interaction_result_v1_size(void);
AETHER_API size_t aether_interaction_state_v1_size(void);
AETHER_API size_t aether_interaction_frame_info_v1_size(void);
AETHER_API aether_status_t aether_interaction_create(int32_t width, int32_t height,
    const char* html, size_t html_length, const aether_interaction_options_v1* options,
    aether_interaction_t* out_session);
AETHER_API aether_status_t aether_interaction_destroy(aether_interaction_t session);
AETHER_API aether_status_t aether_interaction_control_count(aether_interaction_t session, uint32_t* out_count);
AETHER_API aether_status_t aether_interaction_control_info(aether_interaction_t session, uint32_t index,
    aether_interaction_control_info_v1* out_info);
AETHER_API aether_status_t aether_interaction_dispatch(aether_interaction_t session,
    const aether_interaction_event_v1* event, aether_interaction_result_v1* out_result);
AETHER_API aether_status_t aether_interaction_resize(aether_interaction_t session,
    int32_t width, int32_t height, aether_interaction_result_v1* out_result);
AETHER_API aether_status_t aether_interaction_render(aether_interaction_t session,
    aether_interaction_result_v1* out_result);
AETHER_API aether_status_t aether_interaction_copy_frame(aether_interaction_t session,
    aether_interaction_frame_info_v1* out_info, uint8_t* destination, size_t capacity);
AETHER_API aether_status_t aether_interaction_state(aether_interaction_t session,
    aether_interaction_state_v1* out_state);

#ifdef __cplusplus
}
#endif

#endif /* AETHER_AETHER_H */
