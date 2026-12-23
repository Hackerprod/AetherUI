cmake_minimum_required(VERSION 3.16)
project(AetherUI VERSION 0.1.0 LANGUAGES C CXX)

include(CTest)
include(CMakePackageConfigHelpers)
include(GNUInstallDirs)

option(AETHERUI_BUILD_TESTS "Build the AetherUI native test executables" "${BUILD_TESTING}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

add_library(aether_core SHARED
    src/abi/aether_abi.cpp
    src/abi/aether_text_edit.cpp
    src/editing/text_properties.cpp
    src/editing/text_segmentation.cpp
    src/editing/text_edit.cpp
    src/editing/text_edit_geometry.cpp
    src/abi/aether_b0_source.cpp
    src/rendering/html_ltr/b0_source_session.cpp
    src/rendering/html_ltr/b2_session_provenance.cpp
    src/abi/aether_surface.cpp
    src/abi/aether_gpu_surface.cpp
    src/abi/aether_interaction.cpp
    src/rendering/html_ltr/interaction_state.cpp
    src/rendering/html_ltr/interaction_native.cpp
    src/rendering/html_ltr/admission.cpp
    src/rendering/html_ltr/font_provider.cpp
    src/rendering/html_ltr/persistent_font_provider.cpp
    src/rendering/html_ltr/interaction_preparation.cpp
    src/rendering/html_ltr/session.cpp
    src/rendering/html_ltr/paint_finalize.cpp
    src/rendering/text/truetype_outline.cpp
    src/rendering/text/truetype_cmap.cpp
    src/rendering/text/truetype_raster.cpp
    src/rendering/text/real_font_binding.cpp
    src/rendering/text/real_font_metrics.cpp
    src/rendering/native_frame.cpp
    src/rendering/preparation/paint_snapshot.cpp
    src/rendering/preparation/aether_command_source.cpp
    src/rendering/preparation/native_command_source.cpp
    src/rendering/software/software_renderer.cpp
    src/rendering/general/text_host.cpp
    src/rendering/general/general_render.cpp
    src/abi/aether_text_host.cpp
    src/abi/aether_image_store.cpp
    src/dom/node.cpp
    src/dom/element_node.cpp
    src/dom/document_node.cpp
    src/dom/html_parser.cpp
    src/images/image_decode.cpp
    src/rendering/html_ltr/image_registry.cpp
    src/css/css_length.cpp
    src/css/color_rgba.cpp
    src/css/computed_style.cpp
    src/css/frozen_style.cpp
    src/css/style_freeze.cpp
    src/css/style_c_export.cpp
    src/css/frozen_c_string.cpp
    src/css/frozen_node_record.cpp
    src/css/immutable_style_backing.cpp
    src/css/style_map_version.cpp
    src/css/style_revision.cpp
    src/css/frozen_measure_read.cpp
    src/css/border_radii.cpp
    src/css/background_layers.cpp
    src/css/backdrop_filters.cpp
    src/css/transforms.cpp
    src/css/linear_gradient.cpp
    src/css/text_transform.cpp
    src/css/css_parser.cpp
    src/css/selector.cpp
    src/css/style_resolver.cpp
    src/primitives/geometry.cpp
    src/layout/layout_box.cpp
    src/layout/box_model.cpp
    src/layout/form_controls.cpp
    src/layout/inline_text.cpp
    src/layout/inline_break.cpp
    src/layout/line_break.cpp
    src/layout/flex_resolver.cpp
    src/layout/intrinsic_sizing.cpp
    src/layout/margin_adjacency.cpp
    src/layout/text_justify.cpp
    src/layout/table_layout.cpp
    src/layout/scrollbar_geometry.cpp
    src/layout/layout_engine.cpp
    src/layout/layout_flex.cpp
    src/layout/layout_grid.cpp
    src/layout/layout_positioned.cpp
    src/layout/layout_scroll.cpp
    src/layout/layout_scrollbar.cpp
    src/layout/layout_table.cpp
    src/rendering/display_list.cpp
    src/rendering/display_list_builder.cpp
    src/rendering/background_image_geometry.cpp
    src/rendering/transform_matrix.cpp
    src/rendering/border_painter.cpp
    src/rendering/render_plan.cpp
    src/rendering/stacking.cpp
    src/animations/transition_runtime.cpp
    src/animations/contextual_transitions.cpp
    src/style_runtime/style_values.cpp
    src/style_runtime/style_computed.cpp
    src/style_runtime/style_property_registry.cpp
    src/style_runtime/builtin_properties.cpp
    src/style_runtime/shadow_values.cpp
    src/style_runtime/transition_properties.cpp
    src/style_runtime/cascade.cpp
    src/style_runtime/selector_matcher.cpp
    src/style_runtime/selector_parser.cpp
    src/style_runtime/rule_index.cpp
    src/style_runtime/css_variable_tokens.cpp
    src/style_runtime/variable_resolver.cpp
    src/style_runtime/custom_property_scope.cpp
    src/style_runtime/frozen_runtime_metadata.cpp
    src/style_runtime/media_condition.cpp
    src/style_runtime/style_diff.cpp
    src/style_runtime/style_source_compiler.cpp
    src/style_runtime/style_runtime_core.cpp
    src/style_runtime/ua_stylesheet.cpp
)

add_library(AetherUI::Core ALIAS aether_core)
find_package(Threads REQUIRED)
target_link_libraries(aether_core PRIVATE Threads::Threads)
target_include_directories(aether_core PRIVATE src/rendering/preparation/include)

target_include_directories(aether_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

target_compile_definitions(aether_core PRIVATE AETHER_EXPORTS)
# Evidence collection only; no resolver reuse/fastpath. Production stays OFF.
option(AETHER_EFFECT_CAPTURE "Capture experimental R0c preparation effects" OFF)
# T1.2 (render propio): resuelve y valida en paralelo cada cuadro que entra al
# rasterizador, sin cambiar lo que se pinta. Solo para pruebas.
option(AETHER_RESOLVED_SHADOW "Resolve and validate every frame alongside the software rasterizer" OFF)
if(AETHER_RESOLVED_SHADOW)
    add_compile_definitions(AETHER_RESOLVED_SHADOW)
endif()
option(AETHER_RESOLVED_PLAN "Build the software rasterizer's paint plan from the resolved frame instead of the prepared events" OFF)
if(AETHER_RESOLVED_PLAN)
    add_compile_definitions(AETHER_RESOLVED_PLAN)
endif()
# Fase 6 (render propio): backend GPU con Direct3D 11, solo en Windows. Las
# pruebas que no necesitan GPU se compilan siempre con las demás.
option(AETHER_GPU_D3D11 "Build the own renderer's Direct3D 11 backend, self-test and demo (Windows)" OFF)
include(src/rendering/gpu/gpu.cmake)
# T6.16: la superficie con GPU (aether_gpu_surface_*) usa el backend cuando
# está; sin él, aether_gpu_surface_create devuelve AETHER_ERROR_UNSUPPORTED.
if(AETHER_GPU_D3D11)
    target_link_libraries(aether_core PRIVATE aether_gpu_d3d11)
    target_compile_definitions(aether_core PRIVATE AETHER_HAS_GPU_D3D11=1)
endif()
if(AETHER_EFFECT_CAPTURE)
    target_compile_definitions(aether_core PRIVATE AETHER_EFFECT_CAPTURE=1)
endif()

set_target_properties(aether_core PROPERTIES
    EXPORT_NAME Core
    VERSION "${PROJECT_VERSION}"
    SOVERSION "${PROJECT_VERSION_MAJOR}"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
)

if(MSVC)
    target_compile_options(aether_core PRIVATE /W4 /utf-8)
    target_compile_definitions(aether_core PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(aether_core PRIVATE -Wall -Wextra -pedantic)
    target_compile_options(aether_core PRIVATE -ffp-contract=off)
endif()

if(AETHERUI_BUILD_TESTS)
    enable_testing()

    # Full user fixture through the native pipeline; not 403 semantic passes.
    add_executable(aether_flexbox_page_test tests/test_flexbox_page.cpp)
    target_link_libraries(aether_flexbox_page_test PRIVATE AetherUI::Core)
    foreach(viewport IN ITEMS 390 768 1440)
        add_test(NAME aether.flexbox-page-${viewport}
            COMMAND aether_flexbox_page_test
                "${CMAKE_CURRENT_SOURCE_DIR}/../bindings/dotnet/tools/AetherUI.Validator/Pages/flexbox_runtime_validation.html"
                "${CMAKE_CURRENT_BINARY_DIR}/flexbox-page/${viewport}" ${viewport} 900)
        set_tests_properties(aether.flexbox-page-${viewport} PROPERTIES TIMEOUT 180 LABELS "integration;flexbox-page")
    endforeach()

    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME aether.validator-artifact-metrics
            COMMAND "${Python3_EXECUTABLE}" -m unittest discover -s
                "${CMAKE_CURRENT_SOURCE_DIR}/../bindings/dotnet/tools/AetherUI.Validator/portable" -v)
        set_tests_properties(aether.validator-artifact-metrics PROPERTIES TIMEOUT 30 LABELS "validator")
    endif()

    # VIS-01: Aether (.NET binding, Direct2D/WARP) vs headless Chrome. The DLL under test is always the one built by
    # this tree ($<TARGET_FILE:aether_core>), never an installed or searched copy. Exit 77 = a prerequisite is missing
    # (Chrome, .NET SDK 10, numpy/Pillow); set AETHER_VISUAL_REQUIRE=1 to turn a skip into a failure.
    # The interpreter needs numpy and Pillow; the generic Python3 search can pick an interpreter without them (then the test skips, 77).
    set(AETHER_VISUAL_PYTHON "" CACHE FILEPATH "Python 3.13+ with numpy and Pillow for aether.visual-* (default: python3.13/python on PATH, else the Python3 interpreter)")
    if(NOT AETHER_VISUAL_PYTHON)
        find_program(AETHER_VISUAL_PYTHON_PATH NAMES python3.13 python)
        if(AETHER_VISUAL_PYTHON_PATH)
            set(AETHER_VISUAL_PYTHON "${AETHER_VISUAL_PYTHON_PATH}")
        elseif(Python3_Interpreter_FOUND)
            set(AETHER_VISUAL_PYTHON "${Python3_EXECUTABLE}")
        endif()
    endif()
    if(WIN32 AND AETHER_VISUAL_PYTHON)
        set(AETHER_VISUAL_RUNNER "${CMAKE_CURRENT_SOURCE_DIR}/../tests/visual/run_visual.py")
        set(AETHER_VISUAL_COMMON --ci --native-dll "$<TARGET_FILE:aether_core>" --work-dir "${CMAKE_BINARY_DIR}/visual")
        # VIS-02: one shard per fixture item directory (aether.visual.<ITEM>), discovered at configure time (CONFIGURE_DEPENDS re-globs
        # at build time, so a new item gets its shard on the next build). The capture tool is built once by the serial setup test
        # aether.visual-build; shards run it read-only (--prebuilt), use their own Chrome profile (unique per process, never killed by
        # image name), out/<ITEM>/ and report-<ITEM>.json, so they are safe under ctest -j.
        file(GLOB AETHER_VISUAL_FIXTURE_HTML CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../tests/visual/fixtures/*/*.html")
        set(AETHER_VISUAL_ITEMS "")
        foreach(html IN LISTS AETHER_VISUAL_FIXTURE_HTML)
            get_filename_component(dir "${html}" DIRECTORY)
            get_filename_component(item "${dir}" NAME)
            list(APPEND AETHER_VISUAL_ITEMS "${item}")
        endforeach()
        list(REMOVE_DUPLICATES AETHER_VISUAL_ITEMS)
        list(SORT AETHER_VISUAL_ITEMS)
        add_test(NAME aether.visual-build
            COMMAND "${AETHER_VISUAL_PYTHON}" -I "${AETHER_VISUAL_RUNNER}" ${AETHER_VISUAL_COMMON} --build-tool-only)
        set_tests_properties(aether.visual-build PROPERTIES
            TIMEOUT 900 RUN_SERIAL TRUE SKIP_RETURN_CODE 77 LABELS "visual" FIXTURES_SETUP aether_visual_tool)
        set(AETHER_VISUAL_SHARDS "")
        foreach(item IN LISTS AETHER_VISUAL_ITEMS)
            add_test(NAME aether.visual.${item}
                COMMAND "${AETHER_VISUAL_PYTHON}" -I "${AETHER_VISUAL_RUNNER}" ${AETHER_VISUAL_COMMON} --prebuilt --item "${item}")
            set_tests_properties(aether.visual.${item} PROPERTIES
                TIMEOUT 400 SKIP_RETURN_CODE 77 LABELS "visual;visual-shard" FIXTURES_REQUIRED aether_visual_tool)
            list(APPEND AETHER_VISUAL_SHARDS "${item}")
        endforeach()
        # aether.visual-fixtures (the pre-VIS-02 name): cheap aggregate that does not render; it fails if the shard list registered
        # here differs from tests/visual/fixtures/* (stale configure), so the union of the shards is always the full fixture set.
        # Run everything with `ctest -L visual-shard` (or -R "aether.visual\.").
        string(REPLACE ";" "," AETHER_VISUAL_SHARD_CSV "${AETHER_VISUAL_SHARDS}")
        add_test(NAME aether.visual-fixtures
            COMMAND "${AETHER_VISUAL_PYTHON}" -I "${AETHER_VISUAL_RUNNER}" --check-shards "${AETHER_VISUAL_SHARD_CSV}")
        set_tests_properties(aether.visual-fixtures PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77 LABELS "visual")
        add_test(NAME aether.visual-selftest
            COMMAND "${AETHER_VISUAL_PYTHON}" -I "${AETHER_VISUAL_RUNNER}" --self-test ${AETHER_VISUAL_COMMON} --prebuilt)
        set_tests_properties(aether.visual-selftest PROPERTIES
            TIMEOUT 600 SKIP_RETURN_CODE 77 LABELS "visual" FIXTURES_REQUIRED aether_visual_tool)
    endif()

    add_executable(aether_smoke_test tests/test_smoke.cpp)
    target_link_libraries(aether_smoke_test PRIVATE AetherUI::Core)
    add_test(NAME aether.smoke COMMAND aether_smoke_test)

    add_executable(aether_abi_c_smoke_test tests/test_abi_c.c)
    target_link_libraries(aether_abi_c_smoke_test PRIVATE AetherUI::Core)
    set_target_properties(aether_abi_c_smoke_test PROPERTIES
        C_STANDARD 11
        C_STANDARD_REQUIRED YES
    )
    add_test(NAME aether.abi-c COMMAND aether_abi_c_smoke_test)

    add_executable(aether_shadow_values_test tests/test_shadow_values.cpp
        src/style_runtime/shadow_values.cpp src/style_runtime/css_variable_tokens.cpp
        src/css/css_length.cpp)
    target_compile_definitions(aether_shadow_values_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_shadow_values_test PRIVATE AetherUI::Core)
    add_test(NAME aether.shadow-values COMMAND aether_shadow_values_test)

    add_executable(aether_shadow_cascade_test tests/test_shadow_cascade.cpp)
    target_link_libraries(aether_shadow_cascade_test PRIVATE AetherUI::Core)
    add_test(NAME aether.shadow-cascade COMMAND aether_shadow_cascade_test)

    add_executable(aether_shadow_symbols_test tests/test_shadow_symbols.cpp)
    target_link_libraries(aether_shadow_symbols_test PRIVATE AetherUI::Core)
    add_test(NAME aether.shadow-symbols COMMAND aether_shadow_symbols_test)

    add_executable(aether_shadow_grammar_consumers_test tests/test_shadow_grammar_consumers.cpp)
    target_link_libraries(aether_shadow_grammar_consumers_test PRIVATE AetherUI::Core)
    add_test(NAME aether.shadow-grammar-consumers COMMAND aether_shadow_grammar_consumers_test)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(aether_rgb_locale_failure_test tests/test_rgb_locale_failure.cpp
            src/css/color_rgba.cpp src/style_runtime/css_variable_tokens.cpp)
        target_include_directories(aether_rgb_locale_failure_test PRIVATE include)
        target_link_options(aether_rgb_locale_failure_test PRIVATE "-Wl,--wrap=newlocale")
        add_test(NAME aether.rgb-locale-failure COMMAND aether_rgb_locale_failure_test)

        # Interpose the actual conversion calls, not those in an already linked DSO.
        add_executable(aether_css_numeric_locale_failure_test tests/test_css_numeric_locale_failure.cpp
            src/css/css_length.cpp src/css/color_rgba.cpp src/style_runtime/css_variable_tokens.cpp)
        target_include_directories(aether_css_numeric_locale_failure_test PRIVATE include)
        target_link_options(aether_css_numeric_locale_failure_test PRIVATE
            "-Wl,--wrap=newlocale" "-Wl,--wrap=freelocale" "-Wl,--wrap=strtof_l" "-Wl,--wrap=strtod_l")
        add_test(NAME aether.css-numeric-locale-failure COMMAND aether_css_numeric_locale_failure_test)
    endif()

    # Process-local locale mutation stays in a separate, serial test executable.
    add_executable(aether_rgb_locale_test tests/test_rgb_locale.cpp)
    target_link_libraries(aether_rgb_locale_test PRIVATE AetherUI::Core)
    add_test(NAME aether.rgb-locale COMMAND aether_rgb_locale_test)

    add_executable(aether_rgb_runtime_test tests/test_rgb_runtime.cpp)
    target_link_libraries(aether_rgb_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.rgb-runtime COMMAND aether_rgb_runtime_test)

    add_executable(aether_background_current_color_test tests/test_background_current_color.cpp)
    target_link_libraries(aether_background_current_color_test PRIVATE AetherUI::Core)
    add_test(NAME aether.background-current-color COMMAND aether_background_current_color_test)

    add_executable(aether_named_colors_test tests/test_named_colors.cpp)
    target_link_libraries(aether_named_colors_test PRIVATE AetherUI::Core)
    add_test(NAME aether.named-colors COMMAND aether_named_colors_test)

    add_executable(aether_named_colors_runtime_test tests/test_named_colors_runtime.cpp)
    target_link_libraries(aether_named_colors_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.named-colors-runtime COMMAND aether_named_colors_runtime_test)

    add_executable(aether_rgb_tokens_test tests/test_rgb_tokens.cpp)
    target_link_libraries(aether_rgb_tokens_test PRIVATE AetherUI::Core)
    add_test(NAME aether.rgb-tokens COMMAND aether_rgb_tokens_test)

    add_executable(aether_color_modern_test tests/test_color_modern.cpp)
    target_link_libraries(aether_color_modern_test PRIVATE AetherUI::Core)
    add_test(NAME aether.color-modern COMMAND aether_color_modern_test)

    add_executable(aether_color_modern_runtime_test tests/test_color_modern_runtime.cpp)
    target_link_libraries(aether_color_modern_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.color-modern-runtime COMMAND aether_color_modern_runtime_test)

    add_executable(aether_css_numeric_conversion_test tests/test_css_numeric_conversion.cpp
        src/css/css_length.cpp)
    target_compile_definitions(aether_css_numeric_conversion_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_css_numeric_conversion_test PRIVATE AetherUI::Core)
    add_test(NAME aether.css-numeric-conversion COMMAND aether_css_numeric_conversion_test)

    add_executable(aether_length_locale_test tests/test_length_locale.cpp)
    target_link_libraries(aether_length_locale_test PRIVATE AetherUI::Core)
    add_test(NAME aether.length-locale COMMAND aether_length_locale_test)

    find_package(Threads REQUIRED)
    add_executable(aether_length_locale_threads_test tests/test_length_locale_threads.cpp)
    target_link_libraries(aether_length_locale_threads_test PRIVATE AetherUI::Core Threads::Threads)
    add_test(NAME aether.length-locale-threads COMMAND aether_length_locale_threads_test)

    add_executable(aether_html_space_tokens_test tests/test_html_space_tokens.cpp)
    add_test(NAME aether.html-space-tokens COMMAND aether_html_space_tokens_test)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        foreach(char_mode signed unsigned)
            add_executable(aether_html_space_tokens_${char_mode}_test tests/test_html_space_tokens.cpp)
            target_compile_options(aether_html_space_tokens_${char_mode}_test PRIVATE -f${char_mode}-char)
            add_test(NAME aether.html-space-tokens-${char_mode} COMMAND aether_html_space_tokens_${char_mode}_test)
        endforeach()
    endif()

    add_executable(aether_class_token_consumers_test tests/test_class_token_consumers.cpp
        src/style_runtime/selector_parser.cpp src/style_runtime/selector_matcher.cpp)
    target_include_directories(aether_class_token_consumers_test PRIVATE include src/style_runtime)
    target_link_libraries(aether_class_token_consumers_test PRIVATE AetherUI::Core)
    add_test(NAME aether.class-token-consumers COMMAND aether_class_token_consumers_test)

    add_executable(aether_class_token_runtime_test tests/test_class_token_runtime.cpp)
    target_link_libraries(aether_class_token_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.class-token-runtime COMMAND aether_class_token_runtime_test)

    add_executable(aether_ascii_text_test tests/test_ascii_text.cpp)
    add_test(NAME aether.ascii-text COMMAND aether_ascii_text_test)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        foreach(char_mode signed unsigned)
            add_executable(aether_ascii_text_${char_mode}_test tests/test_ascii_text.cpp)
            target_compile_options(aether_ascii_text_${char_mode}_test PRIVATE -f${char_mode}-char)
            add_test(NAME aether.ascii-text-${char_mode} COMMAND aether_ascii_text_${char_mode}_test)
        endforeach()
    endif()

    add_executable(aether_selector_attribute_values_test tests/test_selector_attribute_values.cpp
        src/style_runtime/selector_parser.cpp src/style_runtime/selector_matcher.cpp)
    target_include_directories(aether_selector_attribute_values_test PRIVATE include src/style_runtime)
    add_test(NAME aether.selector-attribute-values COMMAND aether_selector_attribute_values_test)

    add_executable(aether_html_attribute_values_runtime_test tests/test_html_attribute_values_runtime.cpp)
    target_link_libraries(aether_html_attribute_values_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-attribute-values-runtime COMMAND aether_html_attribute_values_runtime_test)

    # Locale changes are process-local; keep this regression in its own executable.
    add_executable(aether_selector_ascii_locale_test tests/test_selector_ascii_locale.cpp
        src/style_runtime/selector_parser.cpp src/style_runtime/selector_matcher.cpp
        src/style_runtime/rule_index.cpp)
    target_include_directories(aether_selector_ascii_locale_test PRIVATE include src/style_runtime)
    target_link_libraries(aether_selector_ascii_locale_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-ascii-locale COMMAND aether_selector_ascii_locale_test)
    if(MSVC)
        target_compile_options(aether_selector_attribute_values_test PRIVATE /utf-8)
        target_compile_options(aether_html_attribute_values_runtime_test PRIVATE /utf-8)
        target_compile_options(aether_selector_ascii_locale_test PRIVATE /utf-8)
    endif()

    add_executable(aether_html_attribute_case_runtime_test tests/test_html_attribute_case_runtime.cpp)
    target_link_libraries(aether_html_attribute_case_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-attribute-case-runtime COMMAND aether_html_attribute_case_runtime_test)

    add_executable(aether_selector_attribute_case_test tests/test_selector_attribute_case.cpp
        src/style_runtime/selector_parser.cpp src/style_runtime/selector_matcher.cpp)
    target_include_directories(aether_selector_attribute_case_test PRIVATE include src/style_runtime)
    add_test(NAME aether.selector-attribute-case COMMAND aether_selector_attribute_case_test)
    if(MSVC)
        target_compile_options(aether_selector_attribute_case_test PRIVATE /utf-8)
    endif()

    add_executable(aether_html_attribute_case_test tests/test_html_attribute_case.cpp)
    target_link_libraries(aether_html_attribute_case_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-attribute-case COMMAND aether_html_attribute_case_test)

    add_executable(aether_html_unquoted_attributes_test tests/test_html_unquoted_attributes.cpp)
    target_link_libraries(aether_html_unquoted_attributes_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-unquoted-attributes COMMAND aether_html_unquoted_attributes_test)

    add_executable(aether_html_attribute_value_whitespace_test tests/test_html_attribute_value_whitespace.cpp)
    target_link_libraries(aether_html_attribute_value_whitespace_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-attribute-value-whitespace COMMAND aether_html_attribute_value_whitespace_test)

    add_executable(aether_html_duplicate_attributes_test tests/test_html_duplicate_attributes.cpp)
    target_link_libraries(aether_html_duplicate_attributes_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-duplicate-attributes COMMAND aether_html_duplicate_attributes_test)

    add_executable(aether_html_numeric_references_test tests/test_html_numeric_references.cpp)
    target_link_libraries(aether_html_numeric_references_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-numeric-references COMMAND aether_html_numeric_references_test)

    add_executable(aether_html_raw_text_test tests/test_html_raw_text.cpp)
    target_link_libraries(aether_html_raw_text_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-raw-text COMMAND aether_html_raw_text_test)

    add_executable(aether_html_rcdata_test tests/test_html_rcdata.cpp)
    target_link_libraries(aether_html_rcdata_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-rcdata COMMAND aether_html_rcdata_test)

    add_executable(aether_html_end_tag_suffix_test tests/test_html_end_tag_suffix.cpp)
    target_link_libraries(aether_html_end_tag_suffix_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-end-tag-suffix COMMAND aether_html_end_tag_suffix_test)

    add_executable(aether_html_comments_test tests/test_html_comments.cpp)
    target_link_libraries(aether_html_comments_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-comments COMMAND aether_html_comments_test)

    add_executable(aether_html_comment_consumers_test tests/test_html_comment_consumers.cpp)
    target_link_libraries(aether_html_comment_consumers_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-comment-consumers COMMAND aether_html_comment_consumers_test)

    add_executable(aether_html_end_tags_test tests/test_html_end_tags.cpp)
    target_link_libraries(aether_html_end_tags_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-end-tags COMMAND aether_html_end_tags_test)

    add_executable(aether_html_tag_open_test tests/test_html_tag_open.cpp)
    target_link_libraries(aether_html_tag_open_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-tag-open COMMAND aether_html_tag_open_test)

    add_executable(aether_html_tag_names_test tests/test_html_tag_names.cpp)
    target_link_libraries(aether_html_tag_names_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-tag-names COMMAND aether_html_tag_names_test)

    add_executable(aether_html_start_tag_eof_test tests/test_html_start_tag_eof.cpp)
    target_link_libraries(aether_html_start_tag_eof_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-start-tag-eof COMMAND aether_html_start_tag_eof_test)

    add_executable(aether_html_start_tag_eof_consumers_test tests/test_html_start_tag_eof_consumers.cpp)
    target_link_libraries(aether_html_start_tag_eof_consumers_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-start-tag-eof-consumers COMMAND aether_html_start_tag_eof_consumers_test)

    add_executable(aether_html_tag_name_consumers_test tests/test_html_tag_name_consumers.cpp
        src/layout/form_controls.cpp src/css/text_transform.cpp)
    target_include_directories(aether_html_tag_name_consumers_test PRIVATE src/layout)
    target_link_libraries(aether_html_tag_name_consumers_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-tag-name-consumers COMMAND aether_html_tag_name_consumers_test)

    add_executable(aether_dom_id_order_test tests/test_dom_id_order.cpp)
    target_link_libraries(aether_dom_id_order_test PRIVATE AetherUI::Core)
    add_test(NAME aether.dom-id-order COMMAND aether_dom_id_order_test)

    add_executable(aether_dom_mutation_integrity_test tests/test_dom_mutation_integrity.cpp)
    target_link_libraries(aether_dom_mutation_integrity_test PRIVATE AetherUI::Core)
    add_test(NAME aether.dom-mutation-integrity COMMAND aether_dom_mutation_integrity_test)

    # Complement public layout/DOM fixtures with an intentionally nonreciprocal
    # private relation and provenance flags independent of tag names.
    add_executable(aether_dom_mutation_boundary_test tests/test_dom_mutation_boundary.cpp)
    target_link_libraries(aether_dom_mutation_boundary_test PRIVATE AetherUI::Core)
    add_test(NAME aether.dom-mutation-boundary COMMAND aether_dom_mutation_boundary_test)

    add_executable(aether_css_component_consumers_test tests/test_css_component_consumers.cpp
        src/style_runtime/css_variable_tokens.cpp src/css/border_radii.cpp
        src/css/background_layers.cpp src/css/backdrop_filters.cpp
        src/css/transforms.cpp src/css/linear_gradient.cpp src/css/css_length.cpp)
    target_compile_definitions(aether_css_component_consumers_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_css_component_consumers_test PRIVATE AetherUI::Core)
    add_test(NAME aether.css-component-consumers COMMAND aether_css_component_consumers_test)

    add_executable(aether_border_radii_test tests/test_border_radii.cpp src/css/border_radii.cpp src/rendering/border_painter.cpp src/style_runtime/css_variable_tokens.cpp)
    target_link_libraries(aether_border_radii_test PRIVATE AetherUI::Core)
    add_test(NAME aether.border-radii COMMAND aether_border_radii_test)

    add_executable(aether_box_model_test tests/test_box_model.cpp src/layout/box_model.cpp)
    target_link_libraries(aether_box_model_test PRIVATE AetherUI::Core)
    add_test(NAME aether.box-model COMMAND aether_box_model_test)

    add_executable(aether_css_calc_test tests/test_css_calc.cpp)
    target_link_libraries(aether_css_calc_test PRIVATE AetherUI::Core)
    add_test(NAME aether.css-calc COMMAND aether_css_calc_test)

    add_executable(aether_flex_resolver_test tests/test_flex_resolver.cpp src/layout/flex_resolver.cpp)
    target_link_libraries(aether_flex_resolver_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-resolver COMMAND aether_flex_resolver_test)

    add_executable(aether_flex_fractional_test tests/test_flex_fractional.cpp)
    target_link_libraries(aether_flex_fractional_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-fractional COMMAND aether_flex_fractional_test)

    add_executable(aether_flex_decoration_test tests/test_flex_decoration.cpp)
    target_link_libraries(aether_flex_decoration_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-decoration COMMAND aether_flex_decoration_test)

    add_executable(aether_flex_intrinsic_basis_test tests/test_flex_intrinsic_basis.cpp)
    target_link_libraries(aether_flex_intrinsic_basis_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-intrinsic-basis COMMAND aether_flex_intrinsic_basis_test)

    add_executable(aether_descendant_intrinsic_width_test tests/test_descendant_intrinsic_width.cpp)
    target_link_libraries(aether_descendant_intrinsic_width_test PRIVATE AetherUI::Core)
    add_test(NAME aether.descendant-intrinsic-width COMMAND aether_descendant_intrinsic_width_test)

    add_executable(aether_cyclic_intrinsic_edges_test tests/test_cyclic_intrinsic_edges.cpp)
    target_link_libraries(aether_cyclic_intrinsic_edges_test PRIVATE AetherUI::Core)
    add_test(NAME aether.cyclic-intrinsic-edges COMMAND aether_cyclic_intrinsic_edges_test)

    add_executable(aether_intrinsic_sizing_test tests/test_intrinsic_sizing.cpp src/layout/intrinsic_sizing.cpp)
    target_include_directories(aether_intrinsic_sizing_test PRIVATE src/layout)
    target_link_libraries(aether_intrinsic_sizing_test PRIVATE AetherUI::Core)
    add_test(NAME aether.intrinsic-sizing COMMAND aether_intrinsic_sizing_test)

    add_executable(aether_inline_text_test tests/test_inline_text.cpp src/layout/inline_text.cpp)
    target_include_directories(aether_inline_text_test PRIVATE src/layout)
    target_link_libraries(aether_inline_text_test PRIVATE AetherUI::Core)
    add_test(NAME aether.inline-text COMMAND aether_inline_text_test)

    add_executable(aether_inline_text_visibility_test
        tests/test_inline_text_visibility.cpp src/layout/inline_text.cpp)
    target_include_directories(aether_inline_text_visibility_test PRIVATE include src/layout)
    add_test(NAME aether.inline-text-visibility COMMAND aether_inline_text_visibility_test)

    add_executable(aether_margin_adjacency_test tests/test_margin_adjacency.cpp src/layout/margin_adjacency.cpp)
    add_test(NAME aether.margin-adjacency COMMAND aether_margin_adjacency_test)

    add_executable(aether_control_sizing_test tests/test_control_sizing.cpp src/layout/form_controls.cpp src/css/text_transform.cpp)
    target_include_directories(aether_control_sizing_test PRIVATE src/layout)
    target_link_libraries(aether_control_sizing_test PRIVATE AetherUI::Core)
    add_test(NAME aether.control-sizing COMMAND aether_control_sizing_test)

    add_executable(aether_linear_gradient_test tests/test_linear_gradient.cpp src/css/linear_gradient.cpp src/style_runtime/css_variable_tokens.cpp)
    target_link_libraries(aether_linear_gradient_test PRIVATE AetherUI::Core)
    add_test(NAME aether.linear-gradient COMMAND aether_linear_gradient_test)

    add_executable(aether_gradient_angle_test tests/test_gradient_angle.cpp
        src/css/linear_gradient.cpp src/style_runtime/css_variable_tokens.cpp)
    target_link_libraries(aether_gradient_angle_test PRIVATE AetherUI::Core Threads::Threads)
    add_test(NAME aether.gradient-angle COMMAND aether_gradient_angle_test)
    set_tests_properties(aether.gradient-angle PROPERTIES RUN_SERIAL TRUE)

    add_executable(aether_gradient_angle_runtime_test tests/test_gradient_angle_runtime.cpp)
    target_link_libraries(aether_gradient_angle_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.gradient-angle-runtime COMMAND aether_gradient_angle_runtime_test)
    set_tests_properties(aether.gradient-angle-runtime PROPERTIES RUN_SERIAL TRUE)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # Interpose the real gradient, dispatch and numeric conversion sources.
        add_executable(aether_gradient_angle_failure_test tests/test_gradient_angle_failure.cpp
            src/style_runtime/builtin_properties.cpp src/style_runtime/transition_properties.cpp
            src/style_runtime/shadow_values.cpp src/style_runtime/css_variable_tokens.cpp
            src/css/css_length.cpp src/css/background_layers.cpp src/css/linear_gradient.cpp
            src/css/color_rgba.cpp src/css/border_radii.cpp src/css/backdrop_filters.cpp src/css/transforms.cpp)
        target_compile_definitions(aether_gradient_angle_failure_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
        target_link_libraries(aether_gradient_angle_failure_test PRIVATE AetherUI::Core)
        target_link_options(aether_gradient_angle_failure_test PRIVATE
            "-Wl,--wrap=newlocale" "-Wl,--wrap=freelocale" "-Wl,--wrap=strtof_l"
            "-Wl,--wrap=strtod_l" "-Wl,--wrap=strtof" "-Wl,--wrap=strtod")
        add_test(NAME aether.gradient-angle-failure COMMAND aether_gradient_angle_failure_test)
    endif()

    add_executable(aether_gradient_boundary_test tests/test_gradient_boundary.cpp
        src/css/linear_gradient.cpp src/css/background_layers.cpp src/style_runtime/css_variable_tokens.cpp)
    target_link_libraries(aether_gradient_boundary_test PRIVATE AetherUI::Core)
    add_test(NAME aether.gradient-boundary COMMAND aether_gradient_boundary_test)

    add_executable(aether_gradient_boundary_runtime_test tests/test_gradient_boundary_runtime.cpp)
    target_link_libraries(aether_gradient_boundary_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.gradient-boundary-runtime COMMAND aether_gradient_boundary_runtime_test)

    # Ciclo 03 (§3.3): coste y píxeles del kernel para gradientes (K1–K7).
    # Compila las fuentes internas en el binario, sin enlazar AetherUI::Core
    # (patrón test_gradient_angle_runtime). Sin assert() para Release.
    # Desviación D1: el plan pedía las 4 fuentes de preparación, pero
    # native_command_source.cpp referencia símbolos ABI (aether_abi_version,
    # aether_display_list_get_command...) que solo existen en Core: con las
    # 4 fuentes el enlace falla. El test usa prepare(Snapshot), que vive en
    # paint_snapshot.cpp y no llama a ese archivo (es el conversor
    # display-list -> Snapshot, que el test K no ejercita); se compilan
    # las otras 3. Es lo mismo que hace la sonda del scout al enlazar la
    # librería estática: el archivo solo se extrae si algo lo referencia.
    add_executable(aether_gradient_cost_test tests/test_gradient_cost.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_gradient_cost_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_gradient_cost_test PRIVATE cxx_std_20)
    set_target_properties(aether_gradient_cost_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.gradient-cost COMMAND aether_gradient_cost_test)
    # T1.3: coste neutral del cuadro y tabla de factores de la CPU.
    add_executable(aether_frame_cost_test tests/test_frame_cost.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_frame_cost_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_frame_cost_test PRIVATE cxx_std_20)
    set_target_properties(aether_frame_cost_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.b2-frame-cost COMMAND aether_frame_cost_test)
    # T1.2 paso 4: admision por capacidades del backend y motivo de cada rechazo.
    add_executable(aether_backend_capabilities_test tests/test_backend_capabilities.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_backend_capabilities_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_backend_capabilities_test PRIVATE cxx_std_20)
    set_target_properties(aether_backend_capabilities_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.b2-backend-capabilities COMMAND aether_backend_capabilities_test)

    # T4.2: relleno de color con radios por esquina y elipticos; tramos y
    # oraculo iguales, cobertura cerca de la verdadera y simetria exacta.
    add_executable(aether_elliptic_fill_test tests/test_elliptic_fill.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_elliptic_fill_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_elliptic_fill_test PRIVATE cxx_std_20)
    set_target_properties(aether_elliptic_fill_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.b2-elliptic-fill COMMAND aether_elliptic_fill_test)

    # T4.4: estilos de borde punteado, doble, groove, ridge, inset y outset en
    # lados rectos; tramos = oraculo = referencia aparte, y lo que se ve.
    add_executable(aether_border_styles_test tests/test_border_styles.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_border_styles_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_border_styles_test PRIVATE cxx_std_20)
    set_target_properties(aether_border_styles_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.b2-border-styles COMMAND aether_border_styles_test)

    # T4.7: recortes redondeados anidados y bordes bajo un recorte redondeado;
    # cobertura igual a las muestras del nucleo, sin fugas, tramos = oraculo.
    add_executable(aether_nested_rounded_clip_test tests/test_nested_rounded_clip.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_nested_rounded_clip_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_nested_rounded_clip_test PRIVATE cxx_std_20)
    set_target_properties(aether_nested_rounded_clip_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.nested-rounded-clip COMMAND aether_nested_rounded_clip_test)

    # T4.2, octavo paso: lados discontinuos en bordes con radios por esquina y
    # elipticos; longitud de arco, reparto, cobertura igual a las muestras del
    # nucleo con una definicion escrita aparte, tramos = oraculo y cobro.
    add_executable(aether_rounded_dash_test tests/test_rounded_dash.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_rounded_dash_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_rounded_dash_test PRIVATE cxx_std_20)
    set_target_properties(aether_rounded_dash_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.rounded-dash COMMAND aether_rounded_dash_test)
    add_executable(aether_rounded_dash_cuts_test tests/test_rounded_dash_cuts.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_rounded_dash_cuts_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_rounded_dash_cuts_test PRIVATE cxx_std_20)
    set_target_properties(aether_rounded_dash_cuts_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.rounded-dash-cuts COMMAND aether_rounded_dash_cuts_test)

    # T4.2, decimoquinto paso: bordes rectos con estilos fuera del interior de
    # banda (straight_styled_sums): mismos bytes con el atajo y sin el, por
    # tramos y por el oraculo; dot() = dot_terms.
    add_executable(aether_straight_border_styles_test tests/test_straight_border_styles.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_straight_border_styles_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_definitions(aether_straight_border_styles_test PRIVATE AETHER_STRAIGHT_STYLE_COUNT)
    target_compile_features(aether_straight_border_styles_test PRIVATE cxx_std_20)
    set_target_properties(aether_straight_border_styles_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.straight-border-styles COMMAND aether_straight_border_styles_test)

    # T4.2, decimosexto paso: bordes con radios con lados doble, groove o ridge
    # con los contornos intermedios calculados una vez por pixel; mismos bytes
    # con el atajo y sin el, y contornos iguales a inside_inset.
    add_executable(aether_rounded_border_styles_test tests/test_rounded_border_styles.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_rounded_border_styles_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_definitions(aether_rounded_border_styles_test PRIVATE AETHER_ROUNDED_STYLE_COUNT)
    target_compile_features(aether_rounded_border_styles_test PRIVATE cxx_std_20)
    set_target_properties(aether_rounded_border_styles_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.rounded-border-styles COMMAND aether_rounded_border_styles_test)

    # T4.2, decimoctavo paso: interior de banda doble, groove, ridge, inset u
    # outset con la suma recordada por fila o columna; mismos bytes con el
    # recuerdo y sin el.
    add_executable(aether_layered_band_memo_test tests/test_layered_band_memo.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_layered_band_memo_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_definitions(aether_layered_band_memo_test PRIVATE AETHER_LAYERED_BAND_COUNT)
    target_compile_features(aether_layered_band_memo_test PRIVATE cxx_std_20)
    set_target_properties(aether_layered_band_memo_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.layered-band-memo COMMAND aether_layered_band_memo_test)
    add_executable(aether_rounded_styled_blocks_test tests/test_rounded_styled_blocks.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_rounded_styled_blocks_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_definitions(aether_rounded_styled_blocks_test PRIVATE AETHER_ROUNDED_BLOCK_COUNT)
    target_compile_features(aether_rounded_styled_blocks_test PRIVATE cxx_std_20)
    set_target_properties(aether_rounded_styled_blocks_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.rounded-styled-blocks COMMAND aether_rounded_styled_blocks_test)
    # T4.2, vigesimo paso: RampCursor da los mismos bits que gradient_sample y
    # el cuadro sale igual con el y sin el.
    add_executable(aether_ramp_cursor_test tests/test_ramp_cursor.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_ramp_cursor_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_definitions(aether_ramp_cursor_test PRIVATE AETHER_GRADIENT_COUNT AETHER_RAMP_CURSOR_COUNT)
    target_compile_features(aether_ramp_cursor_test PRIVATE cxx_std_20)
    set_target_properties(aether_ramp_cursor_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.ramp-cursor COMMAND aether_ramp_cursor_test)
    # T4.2, vigesimo primer paso: rounded_area, corners_area y joint_area con
    # terminos por subcolumna y subfila dan lo mismo que muestra a muestra.
    add_executable(aether_grid_coverage_test tests/test_grid_coverage.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_grid_coverage_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_definitions(aether_grid_coverage_test PRIVATE AETHER_GRID_COVERAGE_COUNT)
    target_compile_features(aether_grid_coverage_test PRIVATE cxx_std_20)
    set_target_properties(aether_grid_coverage_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.grid-coverage COMMAND aether_grid_coverage_test)

    # T4.7, segundo paso: sombras rectangulares bajo recortes redondeados
    # (uniformes, por esquina, elipticos y anidados): cobertura igual a la
    # definicion por celdas escrita aparte, igual al recorte rectangular fuera
    # de las esquinas, tramos = oraculo y cobro contado pixel a pixel.
    add_executable(aether_shadow_rounded_clip_test tests/test_shadow_rounded_clip.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_shadow_rounded_clip_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_shadow_rounded_clip_test PRIVATE cxx_std_20)
    # Cuenta las evaluaciones de Phi y de Psi de las sombras con radio (RS_COUNT):
    # la prueba compara lo cobrado con lo hecho.
    target_compile_definitions(aether_shadow_rounded_clip_test PRIVATE RS_COUNT)
    set_target_properties(aether_shadow_rounded_clip_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.shadow-rounded-clip COMMAND aether_shadow_rounded_clip_test)

    # T4.2, undecimo paso: sombras con radios repetidas en coordenadas locales.
    # Mismos bytes con reutilizacion y sin ella, tramos = oraculo, evaluaciones
    # hechas = cobradas, y tablas locales frente a absolutas.
    add_executable(aether_shadow_repeated_test tests/test_shadow_repeated.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_shadow_repeated_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_shadow_repeated_test PRIVATE cxx_std_20)
    target_compile_definitions(aether_shadow_repeated_test PRIVATE RS_COUNT)
    set_target_properties(aether_shadow_repeated_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.shadow-repeated COMMAND aether_shadow_repeated_test)

    # T4.2, decimoseptimo paso: sombras con radio sin calcular lo que da cero
    # (tramo llano de las filas especiales y muescas sin parte en B). Mismas
    # coberturas bit a bit con los atajos y sin ellos, y mismos bytes y trabajo
    # al pintar por tramos y por el oraculo.
    add_executable(aether_shadow_plain_rows_test tests/test_shadow_plain_rows.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_shadow_plain_rows_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_shadow_plain_rows_test PRIVATE cxx_std_20)
    target_compile_definitions(aether_shadow_plain_rows_test PRIVATE RS_COUNT)
    set_target_properties(aether_shadow_plain_rows_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.shadow-plain-rows COMMAND aether_shadow_plain_rows_test)

    # T4.2, duodecimo paso: pixeles de degradado enteros dentro de una esquina curva.
    add_executable(aether_gradient_whole_corners_test tests/test_gradient_whole_corners.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_gradient_whole_corners_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_gradient_whole_corners_test PRIVATE cxx_std_20)
    target_compile_definitions(aether_gradient_whole_corners_test PRIVATE AETHER_GRADIENT_COUNT)
    set_target_properties(aether_gradient_whole_corners_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.gradient-whole-corners COMMAND aether_gradient_whole_corners_test)

    # T2.3: la tabla plana de mascaras del cuadro devuelve los mismos estados
    # que el arbol al que sustituye (repetidas, limites, cancelacion).
    add_executable(aether_mask_lookup_test tests/test_mask_lookup.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_mask_lookup_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_mask_lookup_test PRIVATE cxx_std_20)
    if(NOT MSVC)
        target_compile_options(aether_mask_lookup_test PRIVATE -Wall -Wextra -pedantic -UNDEBUG)
    else()
        target_compile_options(aether_mask_lookup_test PRIVATE /UNDEBUG)
    endif()
    set_target_properties(aether_mask_lookup_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.mask-lookup COMMAND aether_mask_lookup_test)

    # T2.3: conjunto de punteros que conserva su tabla entre cuadros.
    add_executable(aether_pointer_set_test tests/test_pointer_set.cpp)
    target_compile_features(aether_pointer_set_test PRIVATE cxx_std_20)
    if(NOT MSVC)
        target_compile_options(aether_pointer_set_test PRIVATE -Wall -Wextra -pedantic -UNDEBUG)
    else()
        target_compile_options(aether_pointer_set_test PRIVATE /UNDEBUG)
    endif()
    set_target_properties(aether_pointer_set_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.pointer-set COMMAND aether_pointer_set_test)

    # T1.6: desalojo por uso reciente en las caches del host de texto.
    add_executable(aether_text_host_cache_test tests/test_text_host_cache.cpp
        src/rendering/general/text_host.cpp
        src/rendering/text/truetype_outline.cpp
        src/rendering/text/truetype_cmap.cpp
        src/rendering/text/truetype_raster.cpp
        src/rendering/text/real_font_metrics.cpp)
    target_include_directories(aether_text_host_cache_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_text_host_cache_test PRIVATE cxx_std_20)
    if(NOT MSVC)
        target_compile_options(aether_text_host_cache_test PRIVATE -Wall -Wextra -pedantic -UNDEBUG)
    else()
        target_compile_options(aether_text_host_cache_test PRIVATE /UNDEBUG)
    endif()
    set_target_properties(aether_text_host_cache_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.text-host-cache COMMAND aether_text_host_cache_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf")

    # T3.2: metricas completas de la fuente (OS/2, post, hhea) y geometria de decoraciones.
    add_executable(aether_font_tables_test tests/test_font_tables.cpp
        src/rendering/text/real_font_metrics.cpp)
    target_include_directories(aether_font_tables_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_font_tables_test PRIVATE cxx_std_20)
    if(NOT MSVC)
        target_compile_options(aether_font_tables_test PRIVATE -Wall -Wextra -pedantic -UNDEBUG)
    else()
        target_compile_options(aether_font_tables_test PRIVATE /UNDEBUG)
    endif()
    set_target_properties(aether_font_tables_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.font-tables COMMAND aether_font_tables_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts")

    # T3.2 y T3.4 en el host de texto: altura x de OS/2, kerning GPOS y kern.
    add_executable(aether_text_typography_test tests/test_text_typography.cpp
        src/rendering/general/text_host.cpp
        src/rendering/text/truetype_outline.cpp
        src/rendering/text/truetype_cmap.cpp
        src/rendering/text/truetype_raster.cpp
        src/rendering/text/real_font_metrics.cpp)
    target_include_directories(aether_text_typography_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_text_typography_test PRIVATE cxx_std_20)
    if(NOT MSVC)
        target_compile_options(aether_text_typography_test PRIVATE -Wall -Wextra -pedantic -UNDEBUG)
    else()
        target_compile_options(aether_text_typography_test PRIVATE /UNDEBUG)
    endif()
    set_target_properties(aether_text_typography_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.text-typography COMMAND aether_text_typography_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts")

    # T7.2: algoritmo bidireccional de Unicode (UAX #9), conformidad con el subconjunto versionado de
    # BidiTest.txt y BidiCharacterTest.txt (los ficheros completos con AETHER_UCD_DIR o un segundo argumento).
    add_executable(aether_text_bidi_test tests/test_text_bidi.cpp)
    target_compile_features(aether_text_bidi_test PRIVATE cxx_std_20)
    if(NOT MSVC)
        target_compile_options(aether_text_bidi_test PRIVATE -Wall -Wextra -pedantic -UNDEBUG)
    else()
        target_compile_options(aether_text_bidi_test PRIVATE /UNDEBUG)
    endif()
    set_target_properties(aether_text_bidi_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.text-bidi COMMAND aether_text_bidi_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bidi")

    # T7.1: modelado OpenType propio (GSUB, GPOS, kern, normalizacion, marcas sin GPOS), igual glifo a
    # glifo al corpus de referencia de tests/fixtures/shaping (AETHER_SHAPING_CORPUS para uno mayor).
    add_executable(aether_text_shaping_test tests/test_text_shaping.cpp)
    target_compile_features(aether_text_shaping_test PRIVATE cxx_std_20)
    if(NOT MSVC)
        target_compile_options(aether_text_shaping_test PRIVATE -Wall -Wextra -pedantic -UNDEBUG)
    else()
        target_compile_options(aether_text_shaping_test PRIVATE /UNDEBUG)
    endif()
    set_target_properties(aether_text_shaping_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.text-shaping COMMAND aether_text_shaping_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/shaping"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts")

    # T3.9: fuzzing del lector de fuentes (native/fuzz). Sin AETHER_LIBFUZZER
    # cada objetivo es un ejecutable normal que repite las fuentes de prueba y
    # sus mutaciones deterministas: la ejecucion corta de la bateria. Con clang y
    # -DAETHER_LIBFUZZER=ON son objetivos libFuzzer para las ejecuciones largas
    # (ver native/fuzz/README.md).
    option(AETHER_LIBFUZZER "Compila native/fuzz como objetivos libFuzzer (clang)" OFF)
    set(AETHER_FUZZ_MUTATIONS 150 CACHE STRING "Mutaciones por semilla en la ejecucion corta de native/fuzz")
    foreach(fuzz_target font_load glyph_outline glyph_raster text_host text_shaping)
        set(fuzz_sources fuzz/fuzz_${fuzz_target}.cpp
            src/rendering/text/truetype_outline.cpp
            src/rendering/text/truetype_cmap.cpp
            src/rendering/text/truetype_raster.cpp
            src/rendering/text/real_font_metrics.cpp)
        if(fuzz_target STREQUAL "text_host")
            list(APPEND fuzz_sources src/rendering/general/text_host.cpp)
        endif()
        add_executable(aether_fuzz_${fuzz_target} ${fuzz_sources})
        target_include_directories(aether_fuzz_${fuzz_target} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/include")
        target_compile_features(aether_fuzz_${fuzz_target} PRIVATE cxx_std_20)
        set_target_properties(aether_fuzz_${fuzz_target} PROPERTIES CXX_EXTENSIONS OFF)
        if(NOT MSVC)
            target_compile_options(aether_fuzz_${fuzz_target} PRIVATE -Wall -Wextra -pedantic)
        endif()
        if(AETHER_LIBFUZZER)
            target_compile_definitions(aether_fuzz_${fuzz_target} PRIVATE AETHER_LIBFUZZER)
            target_compile_options(aether_fuzz_${fuzz_target} PRIVATE -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined)
            target_link_options(aether_fuzz_${fuzz_target} PRIVATE -fsanitize=fuzzer,address,undefined)
        else()
            add_test(NAME aether.fuzz-${fuzz_target} COMMAND aether_fuzz_${fuzz_target}
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts" "--mutaciones=${AETHER_FUZZ_MUTATIONS}")
        endif()
    endforeach()

    # Rasterizado de glifos con aristas activas: mismas mascaras que el nucleo anterior.
    add_executable(aether_glyph_raster_exact_test tests/test_glyph_raster_exact.cpp
        src/rendering/text/truetype_outline.cpp
        src/rendering/text/truetype_cmap.cpp
        src/rendering/text/truetype_raster.cpp)
    target_include_directories(aether_glyph_raster_exact_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_glyph_raster_exact_test PRIVATE cxx_std_20)
    if(NOT MSVC)
        target_compile_options(aether_glyph_raster_exact_test PRIVATE -Wall -Wextra -pedantic -UNDEBUG)
    else()
        target_compile_options(aether_glyph_raster_exact_test PRIVATE /UNDEBUG)
    endif()
    set_target_properties(aether_glyph_raster_exact_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.glyph-raster-exact COMMAND aether_glyph_raster_exact_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf" --stride 61)

    # Ciclo 04 (§3.5): coste y píxeles del kernel para box-shadow (K1–K6).
    # Mismo patrón que el test de coste de gradiente: compila las fuentes
    # internas en el binario, sin enlazar AetherUI::Core. Sin assert() para
    # Release. (native_command_source.cpp no se compila: referencia símbolos
    # ABI que solo existen en Core — desviación D1 del ciclo 03.)
    add_executable(aether_shadow_cost_test tests/test_shadow_cost.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_shadow_cost_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_shadow_cost_test PRIVATE cxx_std_20)
    set_target_properties(aether_shadow_cost_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.shadow-cost COMMAND aether_shadow_cost_test)

    # Ciclo 05 (§3.4): coste y píxeles del kernel para translate (K1–K7).
    # Mismo patrón que el test de coste de sombra: compila las fuentes
    # internas en el binario, sin enlazar AetherUI::Core. Sin assert() para
    # Release. (native_command_source.cpp no se compila: referencia símbolos
    # ABI que solo existen en Core — desviación D1 del ciclo 03.)
    add_executable(aether_translate_cost_test tests/test_translate_cost.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_translate_cost_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_translate_cost_test PRIVATE cxx_std_20)
    set_target_properties(aether_translate_cost_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.translate-cost COMMAND aether_translate_cost_test)

    # Ciclo 07 (§3.4): coste y píxeles del kernel para opacity (K1–K8).
    # Mismo patrón que el test de coste de translate: compila las fuentes
    # internas en el binario, sin enlazar AetherUI::Core. Sin assert() para
    # Release. (native_command_source.cpp no se compila: referencia símbolos
    # ABI que solo existen en Core — desviación D1 del ciclo 03.)
    add_executable(aether_opacity_cost_test tests/test_opacity_cost.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_opacity_cost_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_opacity_cost_test PRIVATE cxx_std_20)
    set_target_properties(aether_opacity_cost_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.opacity-cost COMMAND aether_opacity_cost_test)

    # Exercise registered private callbacks, including the shorthand fallback,
    # without adding exports to the public library.
    add_executable(aether_gradient_boundary_dispatch_test tests/test_gradient_boundary_dispatch.cpp
        src/style_runtime/builtin_properties.cpp src/style_runtime/transition_properties.cpp
        src/style_runtime/shadow_values.cpp src/style_runtime/css_variable_tokens.cpp
        src/css/css_length.cpp src/css/background_layers.cpp src/css/linear_gradient.cpp
        src/css/border_radii.cpp src/css/backdrop_filters.cpp src/css/transforms.cpp)
    target_compile_definitions(aether_gradient_boundary_dispatch_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_gradient_boundary_dispatch_test PRIVATE AetherUI::Core)
    add_test(NAME aether.gradient-boundary-dispatch COMMAND aether_gradient_boundary_dispatch_test)

    add_executable(aether_flex_number_pipeline_test tests/test_flex_number_pipeline.cpp)
    target_link_libraries(aether_flex_number_pipeline_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.flex-number-pipeline COMMAND aether_flex_number_pipeline_test)

    # Private registered callbacks and interposed conversions, without exports.
    add_executable(aether_flex_number_registry_test tests/test_flex_number_registry.cpp
        tests/test_flex_number_locale.cpp
        src/style_runtime/builtin_properties.cpp src/style_runtime/transition_properties.cpp
        src/style_runtime/shadow_values.cpp src/style_runtime/css_variable_tokens.cpp
        src/css/css_length.cpp src/css/background_layers.cpp src/css/linear_gradient.cpp
        src/css/border_radii.cpp src/css/backdrop_filters.cpp src/css/transforms.cpp)
    target_compile_definitions(aether_flex_number_registry_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_flex_number_registry_test PRIVATE AetherUI::Core)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(aether_flex_number_registry_test PRIVATE AETHER_FLEX_NUMBER_LOCALE_WRAPPERS)
        target_link_options(aether_flex_number_registry_test PRIVATE
            "-Wl,--wrap=newlocale,--wrap=freelocale,--wrap=strtof_l,--wrap=strtod_l,--wrap=strtof,--wrap=strtod")
    endif()
    add_test(NAME aether.flex-number-registry COMMAND aether_flex_number_registry_test)

    add_executable(aether_opacity_inheritance_test tests/test_opacity_inheritance.cpp)
    target_link_libraries(aether_opacity_inheritance_test PRIVATE AetherUI::Core)
    add_test(NAME aether.opacity-inheritance COMMAND aether_opacity_inheritance_test)

    add_executable(aether_opacity_pipeline_test tests/test_opacity_pipeline.cpp)
    target_link_libraries(aether_opacity_pipeline_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.opacity-pipeline COMMAND aether_opacity_pipeline_test)

    add_executable(aether_transform_origin_dispatch_test tests/test_transform_origin_dispatch.cpp
        tests/test_corner_radius_registry.cpp tests/test_opacity_registry.cpp
        src/style_runtime/builtin_properties.cpp src/style_runtime/transition_properties.cpp
        src/style_runtime/shadow_values.cpp src/style_runtime/css_variable_tokens.cpp
        src/css/css_length.cpp src/css/background_layers.cpp src/css/linear_gradient.cpp
        src/css/border_radii.cpp src/css/backdrop_filters.cpp src/css/transforms.cpp)
    target_compile_definitions(aether_transform_origin_dispatch_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_transform_origin_dispatch_test PRIVATE AetherUI::Core)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(aether_transform_origin_dispatch_test PRIVATE AETHER_OPACITY_LOCALE_WRAPPERS)
        target_link_options(aether_transform_origin_dispatch_test PRIVATE
            "-Wl,--wrap=newlocale,--wrap=freelocale,--wrap=strtod_l,--wrap=strtod,--wrap=strtof")
    endif()
    add_test(NAME aether.transform-origin-dispatch COMMAND aether_transform_origin_dispatch_test)

    add_executable(aether_transform_dispatch_test tests/test_transform_dispatch.cpp
        src/style_runtime/builtin_properties.cpp src/style_runtime/transition_properties.cpp
        src/style_runtime/shadow_values.cpp src/style_runtime/css_variable_tokens.cpp
        src/css/css_length.cpp src/css/background_layers.cpp src/css/linear_gradient.cpp
        src/css/border_radii.cpp src/css/backdrop_filters.cpp src/css/transforms.cpp)
    target_compile_definitions(aether_transform_dispatch_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_transform_dispatch_test PRIVATE AetherUI::Core)
    add_test(NAME aether.transform-dispatch COMMAND aether_transform_dispatch_test)

    add_executable(aether_measure_property_scratch_test tests/test_measure_property_scratch.cpp
        src/style_runtime/builtin_properties.cpp src/style_runtime/transition_properties.cpp
        src/style_runtime/shadow_values.cpp src/style_runtime/css_variable_tokens.cpp
        src/css/css_length.cpp src/css/background_layers.cpp src/css/linear_gradient.cpp
        src/css/border_radii.cpp src/css/backdrop_filters.cpp src/css/transforms.cpp)
    target_compile_definitions(aether_measure_property_scratch_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_measure_property_scratch_test PRIVATE AetherUI::Core)
    add_test(NAME aether.measure-property-scratch COMMAND aether_measure_property_scratch_test)

    add_executable(aether_frozen_style_test tests/test_frozen_style.cpp
        src/css/frozen_style.cpp src/css/style_freeze.cpp src/css/style_c_export.cpp
        src/css/frozen_c_string.cpp)
    target_include_directories(aether_frozen_style_test PRIVATE src)
    target_link_libraries(aether_frozen_style_test PRIVATE AetherUI::Core)
    add_test(NAME aether.frozen-style COMMAND aether_frozen_style_test)

    add_executable(aether_frozen_backing_test tests/test_frozen_backing.cpp
        src/css/frozen_c_string.cpp src/css/frozen_node_record.cpp
        src/css/immutable_style_backing.cpp src/css/style_map_version.cpp
        src/style_runtime/frozen_runtime_metadata.cpp)
    target_include_directories(aether_frozen_backing_test PRIVATE include src)
    add_test(NAME aether.frozen-backing COMMAND aether_frozen_backing_test)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # Compile exporter AND owned free here: both allocation and destruction
        # must reach wrappers, not calls inside an already-linked DSO.
        add_executable(aether_frozen_style_oom_test tests/test_frozen_style_oom.cpp
            src/abi/aether_abi.cpp src/css/computed_style.cpp
            src/css/frozen_style.cpp src/css/style_freeze.cpp src/css/style_c_export.cpp
            src/css/frozen_c_string.cpp)
        target_include_directories(aether_frozen_style_oom_test PRIVATE src)
        target_link_libraries(aether_frozen_style_oom_test PRIVATE AetherUI::Core)
        target_link_options(aether_frozen_style_oom_test PRIVATE "-Wl,--wrap=malloc" "-Wl,--wrap=free")
        add_test(NAME aether.frozen-style-oom COMMAND aether_frozen_style_oom_test)

        add_executable(aether_frozen_backing_oom_test tests/test_frozen_backing_oom.cpp
            src/css/frozen_c_string.cpp src/css/frozen_node_record.cpp
            src/css/immutable_style_backing.cpp src/css/style_map_version.cpp)
        target_include_directories(aether_frozen_backing_oom_test PRIVATE include src)
        target_link_options(aether_frozen_backing_oom_test PRIVATE "-Wl,--wrap=malloc" "-Wl,--wrap=free")
        add_test(NAME aether.frozen-backing-oom COMMAND aether_frozen_backing_oom_test)

        add_executable(aether_immutable_style_revision_test tests/test_immutable_style_revision.cpp
            src/css/style_revision.cpp src/css/style_map_version.cpp
            src/css/immutable_style_backing.cpp src/css/frozen_node_record.cpp
            src/css/frozen_c_string.cpp src/style_runtime/frozen_runtime_metadata.cpp)
        target_include_directories(aether_immutable_style_revision_test PRIVATE include src)
        target_link_options(aether_immutable_style_revision_test PRIVATE "-Wl,--wrap=malloc" "-Wl,--wrap=free")
        add_test(NAME aether.immutable-style-revision COMMAND aether_immutable_style_revision_test)

        add_executable(aether_immutable_style_handle_test tests/test_immutable_style_handle.cpp
            src/abi/aether_abi.cpp src/css/style_resolver.cpp src/css/style_map_version.cpp
            src/css/style_revision.cpp src/css/immutable_style_backing.cpp src/css/frozen_node_record.cpp
            src/css/frozen_c_string.cpp src/css/frozen_style.cpp src/css/style_freeze.cpp
            src/css/style_c_export.cpp src/css/computed_style.cpp src/css/css_length.cpp
            src/css/background_layers.cpp src/css/linear_gradient.cpp src/css/backdrop_filters.cpp)
        target_include_directories(aether_immutable_style_handle_test PRIVATE include src)
        target_compile_options(aether_immutable_style_handle_test PRIVATE -ffunction-sections -fdata-sections -ffp-contract=off)
        target_link_options(aether_immutable_style_handle_test PRIVATE "-Wl,--gc-sections" "-Wl,--wrap=malloc" "-Wl,--wrap=free")
        add_test(NAME aether.immutable-style-handle COMMAND aether_immutable_style_handle_test)

        add_executable(aether_frozen_runtime_metadata_test tests/test_frozen_runtime_metadata.cpp
            src/style_runtime/frozen_runtime_metadata.cpp src/css/frozen_measure_read.cpp
            src/css/frozen_c_string.cpp src/css/style_freeze.cpp src/css/css_length.cpp)
        target_include_directories(aether_frozen_runtime_metadata_test PRIVATE include src)
        add_test(NAME aether.frozen-runtime-metadata COMMAND aether_frozen_runtime_metadata_test)
    endif()

    add_executable(aether_background_layers_test tests/test_background_layers.cpp src/css/background_layers.cpp src/css/linear_gradient.cpp src/style_runtime/css_variable_tokens.cpp)
    target_link_libraries(aether_background_layers_test PRIVATE AetherUI::Core)
    add_test(NAME aether.background-layers COMMAND aether_background_layers_test)

    add_executable(aether_background_image_display_list_test tests/test_background_image_display_list.cpp)
    target_link_libraries(aether_background_image_display_list_test PRIVATE AetherUI::Core)
    add_test(NAME aether.background-image-display-list COMMAND aether_background_image_display_list_test)

    # Ciclo 01: los tests de background-image usan símbolos internos del core
    # (prepare/snapshot/B0SourceSession/finalize_paint/ImageRegistry), no
    # exportados por la .so (visibilidad oculta). Se compilan las fuentes
    # reales del core en los ejecutables, como aether_b2_semantics_core.
    # -UNDEBUG: los tests usan assert() y deben comprobar también en Release.
    get_target_property(background_image_test_sources aether_core SOURCES)
    add_library(aether_background_image_test_core OBJECT ${background_image_test_sources})
    target_include_directories(aether_background_image_test_core PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_background_image_test_core PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_background_image_test_core PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    add_executable(aether_background_image_render_test tests/test_background_image_render.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_background_image_render_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_background_image_render_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_background_image_render_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_background_image_render_test PRIVATE Threads::Threads)
    add_test(NAME aether.background-image-render COMMAND aether_background_image_render_test)
    add_executable(aether_background_image_snapshot_test tests/test_background_image_snapshot.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_background_image_snapshot_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_background_image_snapshot_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_background_image_snapshot_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_background_image_snapshot_test PRIVATE Threads::Threads)
    add_test(NAME aether.background-image-snapshot COMMAND aether_background_image_snapshot_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
    add_executable(aether_b0_background_image_test tests/test_b0_background_image.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_background_image_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_background_image_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_background_image_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_background_image_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-background-image COMMAND aether_b0_background_image_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # Ciclo 06: gradientes g1 en B0. Desviación D1: el plan prescribía no
    # enlazar $<TARGET_OBJECTS:aether_background_image_test_core>, pero ese
    # objeto ES el core (get_target_property SOURCES de aether_core), no las
    # fixtures: B0SourceSession no se exporta del .so (nm -D: sin símbolos)
    # y sin él el enlace falla (verificado por ejecución, implementation.md
    # §4.0). Sin fixtures: los gradientes son procedurales.
    add_executable(aether_b0_gradient_test tests/test_b0_gradient.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_gradient_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_gradient_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_gradient_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_gradient_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-gradient COMMAND aether_b0_gradient_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # Ciclo 08: opacity en B0. Copia verbatim del bloque b0-gradient
    # (ciclo 06, D1): el test usa B0SourceSession + render_a8, que no se
    # exportan del .so, asi que enlaza $<TARGET_OBJECTS:aether_background_image_test_core>
    # (el core, no las fixtures). Sin fixtures: la opacidad es procedural.
    add_executable(aether_b0_opacity_test tests/test_b0_opacity.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_opacity_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_opacity_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_opacity_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_opacity_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-opacity COMMAND aether_b0_opacity_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # Render propio (T2.1): pintar sobre una superficie usada da los mismos bytes
    # que sobre una nueva, con capas de opacidad. Mismo enlace que b0-opacity.
    add_executable(aether_software_clear_skip_test tests/test_software_clear_skip.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_software_clear_skip_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_software_clear_skip_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_software_clear_skip_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_software_clear_skip_test PRIVATE Threads::Threads)
    add_test(NAME aether.b2-clear-skip COMMAND aether_software_clear_skip_test)

    # Render propio (T2.5, T5.2): dano por rectangulos con capas, recortes, bordes,
    # sombras y degradados; mismos bytes que el repintado entero en 10.000
    # secuencias al azar, y el modo de verificacion detecta un dano roto.
    add_executable(aether_software_damage_rects_test tests/test_software_damage_rects.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_software_damage_rects_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_software_damage_rects_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_software_damage_rects_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_software_damage_rects_test PRIVATE Threads::Threads)
    add_test(NAME aether.b2-damage-rects COMMAND aether_software_damage_rects_test)
    # T4.9: filtro de fondo en la CPU, contra una gaussiana en doble precision, y
    # su dano parcial, con la verificacion encendida.
    add_executable(aether_backdrop_filter_test tests/test_backdrop_filter.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_backdrop_filter_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_backdrop_filter_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_backdrop_filter_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_backdrop_filter_test PRIVATE Threads::Threads)
    add_test(NAME aether.b2-backdrop-filter COMMAND aether_backdrop_filter_test)
    # T5.3 segundo paso (ABI 0.52): grupos de opacidad en la lista publica, pintados
    # como capas por la ruta general y guardados entre cuadros.
    add_executable(aether_public_opacity_groups_test tests/test_public_opacity_groups.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_public_opacity_groups_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_public_opacity_groups_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_public_opacity_groups_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_public_opacity_groups_test PRIVATE Threads::Threads)
    add_test(NAME aether.public-opacity-groups COMMAND aether_public_opacity_groups_test
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf)
    # Texto que toma prestado el estilo de su elemento: opacidad una sola vez y
    # background-clip: text con el degradado de la caja entera.
    add_executable(aether_text_opacity_gradient_test tests/test_text_opacity_gradient.cpp)
    target_compile_options(aether_text_opacity_gradient_test PRIVATE -Wall -Wextra -pedantic -UNDEBUG)
    target_link_libraries(aether_text_opacity_gradient_test PRIVATE aether_core)
    add_test(NAME aether.text-opacity-gradient COMMAND aether_text_opacity_gradient_test
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf)
    # T5.3: medida de las capas guardadas por debajo de la lista publica (opcional).
    add_executable(aether_kept_layers_benchmark EXCLUDE_FROM_ALL tests/benchmark_kept_layers.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_kept_layers_benchmark PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_kept_layers_benchmark PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_kept_layers_benchmark PRIVATE -ffp-contract=off)
    target_link_libraries(aether_kept_layers_benchmark PRIVATE Threads::Threads)

    # Render propio (T4.3, coste): la cache de integrales de borde de sombras
    # entre cuadros da los mismos bytes que un FrameStore nuevo.
    add_executable(aether_software_shadow_cache_test tests/test_software_shadow_cache.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_software_shadow_cache_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_software_shadow_cache_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_software_shadow_cache_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_software_shadow_cache_test PRIVATE Threads::Threads)
    add_test(NAME aether.b2-shadow-cache COMMAND aether_software_shadow_cache_test)

    # Render propio (T2.2): la ruta general no vuelve a preparar una lista igual
    # a la del cuadro anterior; bytes e informe iguales a un FrameStore nuevo.
    add_executable(aether_general_prepared_cache_test tests/test_general_prepared_cache.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_general_prepared_cache_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_general_prepared_cache_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_general_prepared_cache_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_general_prepared_cache_test PRIVATE Threads::Threads)
    add_test(NAME aether.b2-prepared-cache COMMAND aether_general_prepared_cache_test
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf)
    # Render propio, T4.1: transformaciones afines completas en la ruta general
    # (giros exactos byte a byte, giros y sesgos contra la cobertura exacta).
    add_executable(aether_general_affine_test tests/test_general_affine.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_general_affine_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_general_affine_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_general_affine_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_general_affine_test PRIVATE Threads::Threads)
    add_test(NAME aether.native-surface-affine COMMAND aether_general_affine_test
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf)
    # Render propio, T6.16: el recorrido de la superficie con GPU (cuadro
    # preparado -> resuelto -> lista de dibujo) sobre paginas reales, con la
    # emulacion del shader, contra la CPU.
    add_executable(aether_gpu_general_test tests/test_gpu_general.cpp
        src/rendering/gpu/encoder.cpp src/rendering/gpu/list_damage.cpp
        src/rendering/gpu/emulator.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_gpu_general_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_gpu_general_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_gpu_general_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_gpu_general_test PRIVATE Threads::Threads)
    add_test(NAME aether.gpu-general COMMAND aether_gpu_general_test
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf)
    # Render propio, T4.6: imagenes de fondo e <img> en la ruta general con un
    # registro de imagenes (todas las combinaciones de size, position y repeat).
    add_executable(aether_general_background_image_test tests/test_general_background_image.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_general_background_image_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_general_background_image_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_general_background_image_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_general_background_image_test PRIVATE Threads::Threads)
    add_test(NAME aether.native-surface-background-general COMMAND aether_general_background_image_test
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf)
    # T4.9: filtro de fondo desde HTML por la ruta general.
    add_executable(aether_general_backdrop_filter_test tests/test_general_backdrop_filter.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_general_backdrop_filter_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_general_backdrop_filter_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_general_backdrop_filter_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_general_backdrop_filter_test PRIVATE Threads::Threads)
    add_test(NAME aether.native-surface-backdrop-general COMMAND aether_general_backdrop_filter_test
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf)
    # Render propio, T3.5 y T3.6 (ABI 0.51): decoraciones de texto y font-style
    # en la ruta general, contra el texto sin decorar y el oraculo.
    add_executable(aether_general_text_decoration_test tests/test_general_text_decoration.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_general_text_decoration_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_general_text_decoration_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_general_text_decoration_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_general_text_decoration_test PRIVATE Threads::Threads)
    add_test(NAME aether.text-decoration COMMAND aether_general_text_decoration_test
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf)
    # Render propio, T4.8 y T4.5: sombra de texto con desenfoque y texto con
    # degradado, contra la gaussiana y el degradado exactos.
    add_executable(aether_general_text_effects_test tests/test_general_text_effects.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_general_text_effects_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_general_text_effects_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_general_text_effects_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_general_text_effects_test PRIVATE Threads::Threads)
    add_test(NAME aether.text-effects COMMAND aether_general_text_effects_test
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf)
    # Render propio: letras de mas de 128 px (y las complejas, antes), por baldosas.
    add_executable(aether_general_large_text_test tests/test_general_large_text.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_general_large_text_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_general_large_text_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_general_large_text_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_general_large_text_test PRIVATE Threads::Threads)
    add_test(NAME aether.text-large COMMAND aether_general_large_text_test
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf)
    # Render propio: simbolos y emoji (reserva con preferencia por la cara en
    # color, secuencias con ZWJ, capas COLR v0 y CPAL) en CPU, referencia y GPU emulada.
    add_executable(aether_general_text_emoji_test tests/test_general_text_emoji.cpp
        src/rendering/gpu/encoder.cpp
        src/rendering/gpu/emulator.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_general_text_emoji_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_general_text_emoji_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_general_text_emoji_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_general_text_emoji_test PRIVATE Threads::Threads)
    add_test(NAME aether.text-emoji COMMAND aether_general_text_emoji_test
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts)
    # Render propio, T2.5: repintado parcial por filas, contra el cuadro nuevo y el oraculo.
    add_executable(aether_general_partial_damage_test tests/test_general_partial_damage.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_general_partial_damage_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_general_partial_damage_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_general_partial_damage_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_general_partial_damage_test PRIVATE Threads::Threads)
    add_test(NAME aether.b2-partial-damage COMMAND aether_general_partial_damage_test
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf)

    # Ciclo 09: box-shadow en B0. Copia verbatim del bloque b0-opacity
    # (ciclo 08): el test usa B0SourceSession + render_a8, que no se
    # exportan del .so, asi que enlaza $<TARGET_OBJECTS:aether_background_image_test_core>
    # (el core, no las fixtures). Sin fixtures: la sombra es procedural.
    add_executable(aether_b0_box_shadow_test tests/test_b0_box_shadow.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_box_shadow_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_box_shadow_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_box_shadow_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_box_shadow_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-box-shadow COMMAND aether_b0_box_shadow_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # Ciclo 10: translate en B0. Copia verbatim del bloque b0-box-shadow
    # (ciclo 09): el test usa B0SourceSession + render_a8, que no se
    # exportan del .so, asi que enlaza $<TARGET_OBJECTS:aether_background_image_test_core>
    # (el core, no las fixtures). Sin PNG en disco: la fila B-T13.13 usa
    # los bytes embebidos de background_image_fixtures.h (patron de
    # test_b0_background_image.cpp); el resto del test es procedural.
    add_executable(aether_b0_translate_test tests/test_b0_translate.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_translate_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_translate_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_translate_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_translate_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-translate COMMAND aether_b0_translate_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # Ciclo 11: texto + translate fraccionario en B0. Copia verbatim del
    # bloque b0-translate (ciclo 10): el test usa B0SourceSession + render_a8,
    # que no se exportan del .so, asi que enlaza
    # $<TARGET_OBJECTS:aether_background_image_test_core> (el core, no las
    # fixtures). Sin fixtures: el texto es procedural (DejaVu Sans).
    add_executable(aether_b0_text_translate_test tests/test_b0_text_translate.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_text_translate_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_text_translate_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_text_translate_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_text_translate_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-text-translate COMMAND aether_b0_text_translate_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # Ciclo 12: <img> (primera rebanada) en B0. Copia verbatim del bloque
    # b0-text-translate (ciclo 11): el test usa B0SourceSession + render_a8,
    # que no se exportan del .so, asi que enlaza
    # $<TARGET_OBJECTS:aether_background_image_test_core> (el core, no las
    # fixtures). Las imágenes red1/rgbw2 son bytes embebidos
    # (background_image_fixtures.h); el texto es procedural (DejaVu Sans).
    add_executable(aether_b0_img_test tests/test_b0_img.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_img_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_img_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_img_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_img_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-img COMMAND aether_b0_img_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # Ciclo 13: text-shadow (blur == 0) en B0. Copia verbatim del bloque
    # b0-text-translate (ciclo 11): el test usa B0SourceSession + render_a8,
    # que no se exportan del .so, asi que enlaza
    # $<TARGET_OBJECTS:aether_background_image_test_core> (el core, no las
    # fixtures). Sin fixtures: el texto es procedural (DejaVu Sans).
    add_executable(aether_b0_text_shadow_test tests/test_b0_text_shadow.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_text_shadow_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_text_shadow_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_text_shadow_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_text_shadow_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-text-shadow COMMAND aether_b0_text_shadow_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # Ciclo 14: scroll horizontal, offset 0, en B0. Copia verbatim del
    # bloque b0-text-shadow (ciclo 13): el test usa B0SourceSession +
    # render_a8, que no se exportan del .so, asi que enlaza
    # $<TARGET_OBJECTS:aether_background_image_test_core>.
    add_executable(aether_b0_scroll_test tests/test_b0_scroll.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_scroll_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_scroll_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_scroll_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_scroll_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-scroll COMMAND aether_b0_scroll_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # Ciclo 18 (§2): scroll con offset > 0 por la API publica B0 (create_v4).
    # Espejo del bloque b0-scroll (ciclo 14).
    add_executable(aether_b0_scroll_offset_test tests/test_b0_scroll_offset.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_scroll_offset_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_scroll_offset_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_scroll_offset_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_scroll_offset_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-scroll-offset COMMAND aether_b0_scroll_offset_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # Ciclo 16 (§3.2): escala entera 2 en B0. Espejo del bloque b0-scroll
    # (ciclo 14): el test usa B0SourceSession + render_a8, que no se
    # exportan del .so, asi que enlaza $<TARGET_OBJECTS:aether_background_image_test_core>.
    add_executable(aether_b0_scale_test tests/test_b0_scale.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_scale_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_scale_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_scale_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_scale_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-scale COMMAND aether_b0_scale_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # Ciclo 17 (T0, §0.2): cablear el test de equivalencia fraccionaria,
    # huerfano hasta ahora. Espejo del bloque b0-scale: usa
    # B0SourceSession/render_a8/internos, que no se exportan del .so,
    # asi que enlaza $<TARGET_OBJECTS:aether_background_image_test_core>.
    # El test toma UN argumento (la fuente regular).
    add_executable(aether_interaction_owned_raster_test tests/test_interaction_owned_raster.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_interaction_owned_raster_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_interaction_owned_raster_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_interaction_owned_raster_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_interaction_owned_raster_test PRIVATE Threads::Threads)
    add_test(NAME aether.interaction-owned-raster COMMAND aether_interaction_owned_raster_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf")

    # Ciclo 17 (§3.2): escalas fraccionarias 1.25/1.5 en B0. Espejo del
    # bloque b0-scale (ciclo 16).
    add_executable(aether_b0_scale_frac_test tests/test_b0_scale_frac.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_scale_frac_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_scale_frac_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_scale_frac_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_scale_frac_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-scale-frac COMMAND aether_b0_scale_frac_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # Ciclo 15: scroll vertical, offset 0, + `height` px, en B0. Espejo
    # del bloque b0-scroll (ciclo 14).
    add_executable(aether_b0_scroll_vertical_test tests/test_b0_scroll_vertical.cpp
        $<TARGET_OBJECTS:aether_background_image_test_core>)
    target_include_directories(aether_b0_scroll_vertical_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_scroll_vertical_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_scroll_vertical_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off -UNDEBUG)
    target_link_libraries(aether_b0_scroll_vertical_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-scroll-vertical COMMAND aether_b0_scroll_vertical_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    add_executable(aether_background_position_parser_test tests/test_background_position_parser.cpp
        src/style_runtime/builtin_properties.cpp src/style_runtime/transition_properties.cpp
        src/style_runtime/shadow_values.cpp src/style_runtime/css_variable_tokens.cpp
        src/css/css_length.cpp src/css/background_layers.cpp src/css/linear_gradient.cpp
        src/css/border_radii.cpp src/css/backdrop_filters.cpp src/css/transforms.cpp)
    target_compile_definitions(aether_background_position_parser_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_background_position_parser_test PRIVATE AetherUI::Core)
    add_test(NAME aether.background-position-parser COMMAND aether_background_position_parser_test)
    add_executable(aether_background_position_pipeline_test tests/test_background_position_pipeline.cpp)
    target_link_libraries(aether_background_position_pipeline_test PRIVATE AetherUI::Core)
    add_test(NAME aether.background-position-pipeline COMMAND aether_background_position_pipeline_test)
    add_executable(aether_background_position_display_list_test tests/test_background_position_display_list.cpp)
    target_link_libraries(aether_background_position_display_list_test PRIVATE AetherUI::Core)
    add_test(NAME aether.background-position-display-list COMMAND aether_background_position_display_list_test)

    add_executable(aether_background_repeat_runtime_test tests/test_background_repeat_runtime.cpp)
    target_link_libraries(aether_background_repeat_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.background-repeat-runtime COMMAND aether_background_repeat_runtime_test)

    add_executable(aether_background_position_context_test tests/test_background_position_context.cpp)
    target_link_libraries(aether_background_position_context_test PRIVATE AetherUI::Core)
    add_test(NAME aether.background-position-context COMMAND aether_background_position_context_test)

    add_executable(aether_background_value_consistency_test tests/test_background_value_consistency.cpp)
    target_link_libraries(aether_background_value_consistency_test PRIVATE AetherUI::Core)
    add_test(NAME aether.background-value-consistency COMMAND aether_background_value_consistency_test)

    add_executable(aether_z_index_test tests/test_z_index.cpp src/rendering/stacking.cpp src/layout/layout_box.cpp
        src/css/style_freeze.cpp src/css/frozen_c_string.cpp src/css/frozen_node_record.cpp
        src/css/immutable_style_backing.cpp src/css/style_map_version.cpp)
    target_include_directories(aether_z_index_test PRIVATE src/rendering)
    target_link_libraries(aether_z_index_test PRIVATE AetherUI::Core)
    add_test(NAME aether.z-index COMMAND aether_z_index_test)

    add_executable(aether_canvas_background_test tests/test_canvas_background.cpp)
    target_link_libraries(aether_canvas_background_test PRIVATE AetherUI::Core)
    add_test(NAME aether.canvas-background COMMAND aether_canvas_background_test)

    # Diagnostic harness for the current Kanban avatar fidelity investigation.
    # It becomes a CTest regression only after the observed layout/painter
    # invariant is established from its numeric output.
    add_executable(aether_avatar_radius_diagnostic tests/test_avatar_radius_diagnostic.cpp)
    target_link_libraries(aether_avatar_radius_diagnostic PRIVATE AetherUI::Core)

    add_executable(aether_background_image_geometry_test tests/test_background_image_geometry.cpp src/rendering/background_image_geometry.cpp)
    target_link_libraries(aether_background_image_geometry_test PRIVATE AetherUI::Core)
    add_test(NAME aether.background-image-geometry COMMAND aether_background_image_geometry_test)

    add_executable(aether_image_decode_test tests/test_image_decode.cpp)
    target_link_libraries(aether_image_decode_test PRIVATE AetherUI::Core)
    add_test(NAME aether.image-decode COMMAND aether_image_decode_test)

    add_executable(aether_background_gradient_tiling_test tests/test_background_gradient_tiling.cpp)
    target_link_libraries(aether_background_gradient_tiling_test PRIVATE AetherUI::Core)
    add_test(NAME aether.background-gradient-tiling COMMAND aether_background_gradient_tiling_test)

    add_executable(aether_backdrop_filters_test tests/test_backdrop_filters.cpp)
    target_link_libraries(aether_backdrop_filters_test PRIVATE AetherUI::Core)
    add_test(NAME aether.backdrop-filters COMMAND aether_backdrop_filters_test)
    add_executable(aether_backdrop_blur_semantics_test tests/test_backdrop_blur_semantics.cpp)
    target_link_libraries(aether_backdrop_blur_semantics_test PRIVATE AetherUI::Core)
    add_test(NAME aether.backdrop-blur-semantics COMMAND aether_backdrop_blur_semantics_test)
    add_executable(aether_tailwind_var_chains_test tests/test_tailwind_var_chains.cpp)
    target_link_libraries(aether_tailwind_var_chains_test PRIVATE AetherUI::Core)
    add_test(NAME aether.tailwind-var-chains COMMAND aether_tailwind_var_chains_test)

    add_executable(aether_text_transform_test tests/test_text_transform.cpp src/css/text_transform.cpp)
    target_link_libraries(aether_text_transform_test PRIVATE AetherUI::Core)
    add_test(NAME aether.text-transform COMMAND aether_text_transform_test)

    # TT: UTF-8 text-transform (full Unicode case mapping) against the Chrome oracle, edit-map round trips, and layout twins.
    add_executable(aether_text_transform_unicode_test tests/test_text_transform_unicode.cpp src/css/text_transform.cpp)
    target_link_libraries(aether_text_transform_unicode_test PRIVATE AetherUI::Core)
    add_test(NAME aether.text-transform-unicode COMMAND aether_text_transform_unicode_test)
    add_executable(aether_text_transform_layout_test tests/test_text_transform_layout.cpp)
    target_link_libraries(aether_text_transform_layout_test PRIVATE AetherUI::Core)
    add_test(NAME aether.text-transform-layout COMMAND aether_text_transform_layout_test)

    add_executable(aether_unicode_case_tables_test tests/test_unicode_case_tables.cpp)
    target_link_libraries(aether_unicode_case_tables_test PRIVATE AetherUI::Core)
    add_test(NAME aether.unicode-case-tables COMMAND aether_unicode_case_tables_test)

    add_executable(aether_text_justify_test tests/test_text_justify.cpp src/layout/text_justify.cpp)
    target_link_libraries(aether_text_justify_test PRIVATE AetherUI::Core)
    add_test(NAME aether.text-justify COMMAND aether_text_justify_test)

    add_executable(aether_text_alignment_test tests/test_text_alignment.cpp)
    target_link_libraries(aether_text_alignment_test PRIVATE AetherUI::Core)
    add_test(NAME aether.text-alignment COMMAND aether_text_alignment_test)

    add_executable(aether_flex_negative_space_test tests/test_flex_negative_space.cpp)
    target_link_libraries(aether_flex_negative_space_test PRIVATE AetherUI::Core)
    target_include_directories(aether_flex_negative_space_test PRIVATE src/layout)
    add_test(NAME aether.flex-negative-space COMMAND aether_flex_negative_space_test)

    add_executable(aether_positioned_auto_margins_test tests/test_positioned_auto_margins.cpp)
    target_link_libraries(aether_positioned_auto_margins_test PRIVATE AetherUI::Core)
    target_include_directories(aether_positioned_auto_margins_test PRIVATE src)
    add_test(NAME aether.positioned-auto-margins COMMAND aether_positioned_auto_margins_test)

    add_executable(aether_auto_margins_test tests/test_auto_margins.cpp)
    target_link_libraries(aether_auto_margins_test PRIVATE AetherUI::Core)
    target_include_directories(aether_auto_margins_test PRIVATE src/layout)
    add_test(NAME aether.auto-margins COMMAND aether_auto_margins_test)

    add_executable(aether_scroll_metrics_test tests/test_scroll_metrics.cpp)
    target_link_libraries(aether_scroll_metrics_test PRIVATE AetherUI::Core)
    add_test(NAME aether.scroll-metrics COMMAND aether_scroll_metrics_test)

    add_executable(aether_scroll_max_height_test tests/test_scroll_max_height.cpp)
    target_link_libraries(aether_scroll_max_height_test PRIVATE AetherUI::Core)
    add_test(NAME aether.scroll-max-height COMMAND aether_scroll_max_height_test)

    # SCROLL-GUTTER (ABI 0.47): classic, layout-taking scrollbars (Chrome-measured rows).
    add_executable(aether_scrollbar_gutter_test tests/test_scrollbar_gutter.cpp)
    target_link_libraries(aether_scrollbar_gutter_test PRIVATE AetherUI::Core)
    add_test(NAME aether.scrollbar-gutter COMMAND aether_scrollbar_gutter_test)

    add_executable(aether_scroll_model_test tests/test_scroll_model.cpp)
    target_link_libraries(aether_scroll_model_test PRIVATE AetherUI::Core)
    add_test(NAME aether.scroll-model COMMAND aether_scroll_model_test)

    add_executable(aether_media_percentage_lengths_test tests/test_media_percentage_lengths.cpp)
    target_link_libraries(aether_media_percentage_lengths_test PRIVATE AetherUI::Core)
    add_test(NAME aether.media-percentage-lengths COMMAND aether_media_percentage_lengths_test)

    add_executable(aether_viewport_units_test tests/test_viewport_units.cpp)
    target_link_libraries(aether_viewport_units_test PRIVATE AetherUI::Core)
    add_test(NAME aether.viewport-units COMMAND aether_viewport_units_test)

    # DPI-01: media queries compare logical px (physical viewport / dpi_scale); resolution features.
    add_executable(aether_media_dpi_test tests/test_media_dpi.cpp)
    target_link_libraries(aether_media_dpi_test PRIVATE AetherUI::Core)
    add_test(NAME aether.media-dpi COMMAND aether_media_dpi_test)

    # GAP-01: flat computed gap resolves rem/em/vw/vh/dpi like the contextual sidecar (was 16px / 1920x1080).
    add_executable(aether_gap_units_test tests/test_gap_units.cpp)
    target_link_libraries(aether_gap_units_test PRIVATE AetherUI::Core)
    add_test(NAME aether.gap-units COMMAND aether_gap_units_test)

    # P0-04b: percentage-bearing min()/max()/clamp()/calc() on sizing, margin, inset and gap.
    add_executable(aether_p04b_sizing_math_test tests/test_p04b_sizing_math.cpp)
    target_link_libraries(aether_p04b_sizing_math_test PRIVATE AetherUI::Core)
    add_test(NAME aether.p04b-sizing-math COMMAND aether_p04b_sizing_math_test)
    add_executable(aether_p04b_math_slots_test tests/test_p04b_math_slots.cpp)
    target_include_directories(aether_p04b_math_slots_test PRIVATE include src)
    target_link_libraries(aether_p04b_math_slots_test PRIVATE AetherUI::Core)
    add_test(NAME aether.p04b-math-slots COMMAND aether_p04b_math_slots_test)

    add_executable(aether_media_typed_values_test tests/test_media_typed_values.cpp)
    target_link_libraries(aether_media_typed_values_test PRIVATE AetherUI::Core)
    add_test(NAME aether.media-typed-values COMMAND aether_media_typed_values_test)

    # Private AST/diagnostic coverage is separate from the public ABI fixture.
    add_executable(aether_media_condition_parser_test tests/test_media_condition_parser.cpp
        src/style_runtime/media_condition.cpp src/style_runtime/css_variable_tokens.cpp
        src/css/css_length.cpp)
    target_include_directories(aether_media_condition_parser_test PRIVATE include src/style_runtime)
    target_compile_definitions(aether_media_condition_parser_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_media_condition_parser_test PRIVATE AetherUI::Core)
    if(NOT MSVC)
        target_compile_options(aether_media_condition_parser_test PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME aether.media-condition-parser COMMAND aether_media_condition_parser_test)

    add_executable(aether_not_strict_list_test tests/test_not_strict_list.cpp)
    target_link_libraries(aether_not_strict_list_test PRIVATE AetherUI::Core)
    add_test(NAME aether.not-strict-list COMMAND aether_not_strict_list_test)

    add_executable(aether_has_relative_anchor_test tests/test_has_relative_anchor.cpp)
    target_link_libraries(aether_has_relative_anchor_test PRIVATE AetherUI::Core)
    add_test(NAME aether.has-relative-anchor COMMAND aether_has_relative_anchor_test)

    add_executable(aether_has_strict_list_test tests/test_has_strict_list.cpp)
    target_link_libraries(aether_has_strict_list_test PRIVATE AetherUI::Core)
    add_test(NAME aether.has-strict-list COMMAND aether_has_strict_list_test)

    # Strict list transactions and metadata without exporting private AST types.
    add_executable(aether_has_strict_list_parser_test tests/test_has_strict_list_parser.cpp
        src/style_runtime/selector_parser.cpp)
    target_include_directories(aether_has_strict_list_parser_test PRIVATE include src/style_runtime)
    add_test(NAME aether.has-strict-list-parser COMMAND aether_has_strict_list_parser_test)

    # Ciclo 06 (Cambio 1, desviación D2): style_source_compiler.cpp llama a
    # aether_linear_gradient_g1_source_supported; todo target que lo compila
    # standalone necesita src/css/linear_gradient.cpp (el .so no lo exporta).
    add_executable(aether_has_strict_list_compiler_test tests/test_has_strict_list_compiler.cpp
        src/style_runtime/style_source_compiler.cpp src/style_runtime/selector_parser.cpp
        src/style_runtime/rule_index.cpp src/style_runtime/media_condition.cpp
        src/style_runtime/css_variable_tokens.cpp src/css/css_length.cpp src/css/linear_gradient.cpp)
    target_include_directories(aether_has_strict_list_compiler_test PRIVATE include src/style_runtime)
    target_compile_definitions(aether_has_strict_list_compiler_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_has_strict_list_compiler_test PRIVATE AetherUI::Core)
    add_test(NAME aether.has-strict-list-compiler COMMAND aether_has_strict_list_compiler_test)

    # Empty forgiving arguments remain valid AST nodes, not universal selectors.
    add_executable(aether_forgiving_empty_list_parser_test tests/test_forgiving_empty_list_parser.cpp
        src/style_runtime/selector_parser.cpp src/style_runtime/selector_matcher.cpp)
    target_include_directories(aether_forgiving_empty_list_parser_test PRIVATE include src/style_runtime)
    add_test(NAME aether.forgiving-empty-list-parser COMMAND aether_forgiving_empty_list_parser_test)

    add_executable(aether_forgiving_empty_list_compiler_test tests/test_forgiving_empty_list_compiler.cpp
        src/style_runtime/style_source_compiler.cpp src/style_runtime/selector_parser.cpp
        src/style_runtime/rule_index.cpp src/style_runtime/media_condition.cpp
        src/style_runtime/css_variable_tokens.cpp src/css/css_length.cpp src/css/linear_gradient.cpp)
    target_include_directories(aether_forgiving_empty_list_compiler_test PRIVATE include src/style_runtime)
    target_compile_definitions(aether_forgiving_empty_list_compiler_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_forgiving_empty_list_compiler_test PRIVATE AetherUI::Core)
    add_test(NAME aether.forgiving-empty-list-compiler COMMAND aether_forgiving_empty_list_compiler_test)

    # SEL-02: Chrome-parity style-rule preludes (non-forgiving list, ignorable branches).
    add_executable(aether_selector_list_rule_test tests/test_selector_list_rule.cpp
        src/style_runtime/style_source_compiler.cpp src/style_runtime/selector_parser.cpp
        src/style_runtime/rule_index.cpp src/style_runtime/media_condition.cpp
        src/style_runtime/css_variable_tokens.cpp src/css/css_length.cpp src/css/linear_gradient.cpp)
    target_include_directories(aether_selector_list_rule_test PRIVATE include src/style_runtime)
    target_compile_definitions(aether_selector_list_rule_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_selector_list_rule_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-list-rule COMMAND aether_selector_list_rule_test)

    add_executable(aether_forgiving_empty_list_test tests/test_forgiving_empty_list.cpp)
    target_link_libraries(aether_forgiving_empty_list_test PRIVATE AetherUI::Core)
    add_test(NAME aether.forgiving-empty-list COMMAND aether_forgiving_empty_list_test)

    # HAS arguments reject pseudo-elements while preserving local list recovery.
    find_package(Threads REQUIRED)
    add_executable(aether_has_pseudo_element_parser_test tests/test_has_pseudo_element_parser.cpp
        src/style_runtime/selector_parser.cpp)
    target_include_directories(aether_has_pseudo_element_parser_test PRIVATE include src/style_runtime)
    target_link_libraries(aether_has_pseudo_element_parser_test PRIVATE Threads::Threads)
    add_test(NAME aether.has-pseudo-element-parser COMMAND aether_has_pseudo_element_parser_test)

    add_executable(aether_has_pseudo_element_compiler_test tests/test_has_pseudo_element_compiler.cpp
        src/style_runtime/style_source_compiler.cpp src/style_runtime/selector_parser.cpp
        src/style_runtime/rule_index.cpp src/style_runtime/media_condition.cpp
        src/style_runtime/css_variable_tokens.cpp src/css/css_length.cpp src/css/linear_gradient.cpp)
    target_include_directories(aether_has_pseudo_element_compiler_test PRIVATE include src/style_runtime)
    target_compile_definitions(aether_has_pseudo_element_compiler_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_has_pseudo_element_compiler_test PRIVATE AetherUI::Core)
    add_test(NAME aether.has-pseudo-element-compiler COMMAND aether_has_pseudo_element_compiler_test)

    add_executable(aether_has_pseudo_element_test tests/test_has_pseudo_element.cpp)
    target_link_libraries(aether_has_pseudo_element_test PRIVATE AetherUI::Core)
    add_test(NAME aether.has-pseudo-element COMMAND aether_has_pseudo_element_test)

    add_executable(aether_selector_attributes_test tests/test_selector_attributes.cpp)
    target_link_libraries(aether_selector_attributes_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-attributes COMMAND aether_selector_attributes_test)

    add_executable(aether_selector_escapes_test tests/test_selector_escapes.cpp)
    target_link_libraries(aether_selector_escapes_test PRIVATE AetherUI::Core)
    if(MSVC)
        target_compile_options(aether_selector_escapes_test PRIVATE /utf-8)
    endif()
    add_test(NAME aether.selector-escapes COMMAND aether_selector_escapes_test)

    # Private EOF/AST coverage, without extending the installed C ABI.
    add_executable(aether_selector_escape_parser_test tests/test_selector_escape_parser.cpp
        src/style_runtime/selector_parser.cpp)
    target_include_directories(aether_selector_escape_parser_test PRIVATE include src/style_runtime)
    add_test(NAME aether.selector-escape-parser COMMAND aether_selector_escape_parser_test)

    # CSS identifier admission is source-based; CDC is contextual to ident/hash.
    add_executable(aether_selector_identifier_start_parser_test tests/test_selector_identifier_start_parser.cpp
        src/style_runtime/selector_parser.cpp)
    target_include_directories(aether_selector_identifier_start_parser_test PRIVATE include src/style_runtime)
    add_test(NAME aether.selector-identifier-start-parser COMMAND aether_selector_identifier_start_parser_test)

    add_executable(aether_selector_identifier_start_compiler_test tests/test_selector_identifier_start_compiler.cpp
        src/style_runtime/style_source_compiler.cpp src/style_runtime/selector_parser.cpp
        src/style_runtime/rule_index.cpp src/style_runtime/media_condition.cpp
        src/style_runtime/css_variable_tokens.cpp src/css/css_length.cpp src/css/linear_gradient.cpp)
    target_include_directories(aether_selector_identifier_start_compiler_test PRIVATE include src/style_runtime)
    target_compile_definitions(aether_selector_identifier_start_compiler_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_selector_identifier_start_compiler_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-identifier-start-compiler COMMAND aether_selector_identifier_start_compiler_test)

    add_executable(aether_selector_identifier_start_runtime_test tests/test_selector_identifier_start_runtime.cpp)
    target_link_libraries(aether_selector_identifier_start_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-identifier-start-runtime COMMAND aether_selector_identifier_start_runtime_test)
    if(MSVC)
        target_compile_options(aether_selector_identifier_start_parser_test PRIVATE /utf-8)
        target_compile_options(aether_selector_identifier_start_runtime_test PRIVATE /utf-8)
    endif()

    # Every direct ID occurrence is a constraint and contributes specificity.
    add_executable(aether_selector_multiple_ids_parser_test tests/test_selector_multiple_ids_parser.cpp
        src/style_runtime/selector_parser.cpp)
    target_include_directories(aether_selector_multiple_ids_parser_test PRIVATE include src/style_runtime)
    add_test(NAME aether.selector-multiple-ids-parser COMMAND aether_selector_multiple_ids_parser_test)

    add_executable(aether_selector_multiple_ids_compiler_test tests/test_selector_multiple_ids_compiler.cpp
        src/style_runtime/style_source_compiler.cpp src/style_runtime/selector_parser.cpp
        src/style_runtime/rule_index.cpp src/style_runtime/media_condition.cpp
        src/style_runtime/css_variable_tokens.cpp src/css/css_length.cpp src/css/linear_gradient.cpp)
    target_include_directories(aether_selector_multiple_ids_compiler_test PRIVATE include src/style_runtime)
    target_compile_definitions(aether_selector_multiple_ids_compiler_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_selector_multiple_ids_compiler_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-multiple-ids-compiler COMMAND aether_selector_multiple_ids_compiler_test)

    add_executable(aether_selector_multiple_ids_test tests/test_selector_multiple_ids.cpp)
    target_link_libraries(aether_selector_multiple_ids_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-multiple-ids COMMAND aether_selector_multiple_ids_test)
    if(MSVC)
        target_compile_options(aether_selector_multiple_ids_parser_test PRIVATE /utf-8)
        target_compile_options(aether_selector_multiple_ids_test PRIVATE /utf-8)
    endif()

    # Comment boundaries, trivia and An+B without exporting private AST types.
    add_executable(aether_selector_comments_parser_test tests/test_selector_comments_parser.cpp
        src/style_runtime/selector_parser.cpp)
    target_include_directories(aether_selector_comments_parser_test PRIVATE include src/style_runtime)
    add_test(NAME aether.selector-comments-parser COMMAND aether_selector_comments_parser_test)

    add_executable(aether_selector_comments_runtime_test tests/test_selector_comments_runtime.cpp)
    target_link_libraries(aether_selector_comments_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-comments-runtime COMMAND aether_selector_comments_runtime_test)

    add_executable(aether_selector_comments_compiler_test tests/test_selector_comments_compiler.cpp
        src/style_runtime/style_source_compiler.cpp src/style_runtime/selector_parser.cpp
        src/style_runtime/media_condition.cpp src/style_runtime/css_variable_tokens.cpp
        src/css/css_length.cpp src/css/linear_gradient.cpp)
    target_include_directories(aether_selector_comments_compiler_test PRIVATE src/style_runtime)
    target_compile_definitions(aether_selector_comments_compiler_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_selector_comments_compiler_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-comments-compiler COMMAND aether_selector_comments_compiler_test)

    # Structural EOF recovery and typed component boundaries; no ABI additions.
    add_executable(aether_stylesheet_eof_test tests/test_stylesheet_eof.cpp)
    target_link_libraries(aether_stylesheet_eof_test PRIVATE AetherUI::Core)
    add_test(NAME aether.stylesheet-eof COMMAND aether_stylesheet_eof_test)

    add_executable(aether_stylesheet_eof_compiler_test tests/test_stylesheet_eof_compiler.cpp
        src/style_runtime/style_source_compiler.cpp src/style_runtime/selector_parser.cpp
        src/style_runtime/media_condition.cpp src/style_runtime/css_variable_tokens.cpp
        src/css/css_length.cpp src/css/linear_gradient.cpp)
    target_include_directories(aether_stylesheet_eof_compiler_test PRIVATE src/style_runtime)
    target_compile_definitions(aether_stylesheet_eof_compiler_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_stylesheet_eof_compiler_test PRIVATE AetherUI::Core)
    add_test(NAME aether.stylesheet-eof-compiler COMMAND aether_stylesheet_eof_compiler_test)

    add_executable(aether_stylesheet_block_index_test tests/test_stylesheet_block_index.cpp
        src/style_runtime/css_variable_tokens.cpp)
    target_include_directories(aether_stylesheet_block_index_test PRIVATE src/style_runtime)
    add_test(NAME aether.stylesheet-block-index COMMAND aether_stylesheet_block_index_test)
    add_test(NAME aether.stylesheet-block-index-deep COMMAND aether_stylesheet_block_index_test deep)

    add_executable(aether_media_condition_iterative_test tests/test_media_condition_iterative.cpp
        src/style_runtime/media_condition.cpp src/style_runtime/css_variable_tokens.cpp
        src/css/css_length.cpp)
    target_include_directories(aether_media_condition_iterative_test PRIVATE include src/style_runtime)
    target_compile_definitions(aether_media_condition_iterative_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_media_condition_iterative_test PRIVATE AetherUI::Core)
    if(NOT MSVC)
        target_compile_options(aether_media_condition_iterative_test PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME aether.media-condition-iterative COMMAND aether_media_condition_iterative_test)

    foreach(mode closed open mixed)
        add_test(NAME aether.stylesheet-eof-${mode}-deep COMMAND aether_stylesheet_eof_test ${mode})
        add_test(NAME aether.stylesheet-eof-compiler-${mode}-deep COMMAND aether_stylesheet_eof_compiler_test ${mode})
    endforeach()

    add_executable(aether_stylesheet_source_order_test tests/test_stylesheet_source_order.cpp)
    target_link_libraries(aether_stylesheet_source_order_test PRIVATE AetherUI::Core)
    add_test(NAME aether.stylesheet-source-order COMMAND aether_stylesheet_source_order_test)

    add_executable(aether_stylesheet_diagnostic_reentrancy_test tests/test_stylesheet_diagnostic_reentrancy.cpp)
    target_link_libraries(aether_stylesheet_diagnostic_reentrancy_test PRIVATE AetherUI::Core)
    add_test(NAME aether.stylesheet-diagnostic-reentrancy COMMAND aether_stylesheet_diagnostic_reentrancy_test)

    add_executable(aether_stylesheet_source_order_compiler_test tests/test_stylesheet_source_order_compiler.cpp
        src/style_runtime/style_source_compiler.cpp src/style_runtime/selector_parser.cpp
        src/style_runtime/media_condition.cpp src/style_runtime/css_variable_tokens.cpp
        src/style_runtime/cascade.cpp src/css/css_length.cpp src/css/linear_gradient.cpp)
    target_include_directories(aether_stylesheet_source_order_compiler_test PRIVATE src/style_runtime)
    target_compile_definitions(aether_stylesheet_source_order_compiler_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_stylesheet_source_order_compiler_test PRIVATE AetherUI::Core)
    add_test(NAME aether.stylesheet-source-order-compiler COMMAND aether_stylesheet_source_order_compiler_test)

    # White-box runtime counters plus a test-only reduced source-size predicate.
    # Compile real core sources into this executable, without exporting test hooks
    # or changing the library's limits. The test TU includes runtime_core.cpp.
    get_target_property(source_order_runtime_sources aether_core SOURCES)
    list(REMOVE_ITEM source_order_runtime_sources
        src/style_runtime/style_runtime_core.cpp src/style_runtime/style_source_compiler.cpp)
    add_executable(aether_stylesheet_source_order_runtime_test
        tests/test_stylesheet_source_order_runtime.cpp tests/test_stylesheet_source_order_small_source.cpp
        ${source_order_runtime_sources})
    target_include_directories(aether_stylesheet_source_order_runtime_test PRIVATE include)
    target_compile_definitions(aether_stylesheet_source_order_runtime_test PRIVATE AETHER_EXPORTS)
    if(MSVC)
        target_compile_options(aether_stylesheet_source_order_runtime_test PRIVATE /W4 /utf-8)
        target_compile_definitions(aether_stylesheet_source_order_runtime_test PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
    else()
        target_compile_options(aether_stylesheet_source_order_runtime_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off)
    endif()
    add_test(NAME aether.stylesheet-source-order-runtime COMMAND aether_stylesheet_source_order_runtime_test)

    # Certificate and fault coverage use authentic runtime code without ABI hooks.
    get_target_property(rule_index_test_sources aether_core SOURCES)
    list(REMOVE_ITEM rule_index_test_sources src/style_runtime/style_runtime_core.cpp)
    add_library(aether_rule_index_test_core OBJECT ${rule_index_test_sources})
    target_include_directories(aether_rule_index_test_core PRIVATE include)
    target_compile_definitions(aether_rule_index_test_core PRIVATE AETHER_EXPORTS)
    if(MSVC)
        target_compile_options(aether_rule_index_test_core PRIVATE /W4 /utf-8)
        target_compile_definitions(aether_rule_index_test_core PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
    else()
        target_compile_options(aether_rule_index_test_core PRIVATE -Wall -Wextra -pedantic -ffp-contract=off)
    endif()
    add_executable(aether_rule_index_test tests/test_rule_index.cpp
        $<TARGET_OBJECTS:aether_rule_index_test_core>)
    target_include_directories(aether_rule_index_test PRIVATE include)
    target_compile_definitions(aether_rule_index_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.rule-index COMMAND aether_rule_index_test)
    add_executable(aether_rule_index_runtime_test tests/test_rule_index_runtime.cpp
        $<TARGET_OBJECTS:aether_rule_index_test_core>)
    target_include_directories(aether_rule_index_runtime_test PRIVATE include)
    target_compile_definitions(aether_rule_index_runtime_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.rule-index-runtime COMMAND aether_rule_index_runtime_test)
    # Temporary nth scope coverage uses the same private core and a TU-only
    # uncached dispatch seam, without exported hooks or persistent test state.
    add_executable(aether_nth_cache_runtime_test tests/test_nth_cache_runtime.cpp
        $<TARGET_OBJECTS:aether_rule_index_test_core>)
    target_include_directories(aether_nth_cache_runtime_test PRIVATE include)
    target_compile_definitions(aether_nth_cache_runtime_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.nth-cache-runtime COMMAND aether_nth_cache_runtime_test)

    add_executable(aether_adjacent_cache_runtime_test tests/test_adjacent_cache_runtime.cpp
        $<TARGET_OBJECTS:aether_rule_index_test_core>)
    target_include_directories(aether_adjacent_cache_runtime_test PRIVATE include)
    target_compile_definitions(aether_adjacent_cache_runtime_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.adjacent-cache-runtime COMMAND aether_adjacent_cache_runtime_test)

    # Reusable payload capture (semantic measure fields, ownership, stamps). Unregistered since before P0-06 (its
    # edits were never run); P0-07 registers it and extends it for text_overflow.
    add_executable(aether_reusable_payload_test tests/test_reusable_payload.cpp $<TARGET_OBJECTS:aether_rule_index_test_core>)
    target_include_directories(aether_reusable_payload_test PRIVATE include)
    target_compile_definitions(aether_reusable_payload_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.reusable-payload COMMAND aether_reusable_payload_test)

    # Opt-in public-ABI benchmark, compilable unchanged against base/candidate.
    add_executable(aether_rule_index_runtime_benchmark EXCLUDE_FROM_ALL
        tests/benchmark_rule_index_runtime.cpp)
    target_link_libraries(aether_rule_index_runtime_benchmark PRIVATE AetherUI::Core)
    add_executable(aether_nth_cache_runtime_benchmark EXCLUDE_FROM_ALL
        tests/benchmark_nth_cache_runtime.cpp)
    target_link_libraries(aether_nth_cache_runtime_benchmark PRIVATE AetherUI::Core)
    add_executable(aether_adjacent_cache_runtime_benchmark EXCLUDE_FROM_ALL
        tests/benchmark_adjacent_cache_runtime.cpp)
    target_link_libraries(aether_adjacent_cache_runtime_benchmark PRIVATE AetherUI::Core)



    # Pseudo-name identity and recursive metadata without exporting private AST types.
    add_executable(aether_pseudo_name_parser_test tests/test_pseudo_name_parser.cpp
        src/style_runtime/selector_parser.cpp)
    target_include_directories(aether_pseudo_name_parser_test PRIVATE include src/style_runtime)
    add_test(NAME aether.pseudo-name-parser COMMAND aether_pseudo_name_parser_test)

    add_executable(aether_pseudo_name_runtime_test tests/test_pseudo_name_runtime.cpp)
    target_link_libraries(aether_pseudo_name_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.pseudo-name-runtime COMMAND aether_pseudo_name_runtime_test)

    add_executable(aether_selector_structure_test tests/test_selector_structure.cpp)
    target_link_libraries(aether_selector_structure_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-structure COMMAND aether_selector_structure_test)

    add_executable(aether_selector_empty_test tests/test_selector_empty.cpp)
    target_link_libraries(aether_selector_empty_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-empty COMMAND aether_selector_empty_test)

    # Empty text nodes are representable internally, but need no new public ABI.
    add_executable(aether_selector_empty_text_test tests/test_selector_empty_text.cpp)
    target_link_libraries(aether_selector_empty_text_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-empty-text COMMAND aether_selector_empty_text_test)

    add_executable(aether_generated_pseudo_updates_test tests/test_generated_pseudo_updates.cpp)
    target_link_libraries(aether_generated_pseudo_updates_test PRIVATE AetherUI::Core)
    add_test(NAME aether.generated-pseudo-updates COMMAND aether_generated_pseudo_updates_test)

    # Private malformed/synthetic-node boundary checks, with no ABI extension.
    add_executable(aether_selector_dom_boundary_test tests/test_selector_dom_boundary.cpp
        src/style_runtime/selector_parser.cpp src/style_runtime/selector_matcher.cpp)
    target_include_directories(aether_selector_dom_boundary_test PRIVATE include src/style_runtime)
    add_test(NAME aether.selector-dom-boundary COMMAND aether_selector_dom_boundary_test)

    # Bounded ordinary-DOM fixtures for the preparation-local ancestor-ID filter.
    add_executable(aether_selector_ancestor_ids_test tests/test_selector_ancestor_ids.cpp
        src/style_runtime/selector_parser.cpp src/style_runtime/selector_matcher.cpp)
    target_include_directories(aether_selector_ancestor_ids_test PRIVATE include src/style_runtime)
    add_test(NAME aether.selector-ancestor-ids COMMAND aether_selector_ancestor_ids_test)

    add_executable(aether_selector_ancestor_ids_runtime_test tests/test_selector_ancestor_ids_runtime.cpp)
    target_link_libraries(aether_selector_ancestor_ids_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-ancestor-ids-runtime COMMAND aether_selector_ancestor_ids_runtime_test)

    add_executable(aether_selector_nth_cache_test tests/test_selector_nth_cache.cpp
        src/style_runtime/selector_parser.cpp src/style_runtime/selector_matcher.cpp)
    target_include_directories(aether_selector_nth_cache_test PRIVATE include src/style_runtime)
    add_test(NAME aether.selector-nth-cache COMMAND aether_selector_nth_cache_test)

    add_executable(aether_selector_adjacent_cache_test tests/test_selector_adjacent_cache.cpp
        src/style_runtime/selector_parser.cpp src/style_runtime/selector_matcher.cpp)
    target_include_directories(aether_selector_adjacent_cache_test PRIVATE include src/style_runtime)
    add_test(NAME aether.selector-adjacent-cache COMMAND aether_selector_adjacent_cache_test)

    add_executable(aether_selector_edge_children_test tests/test_selector_edge_children.cpp
        src/style_runtime/selector_parser.cpp src/style_runtime/selector_matcher.cpp)
    target_include_directories(aether_selector_edge_children_test PRIVATE include src/style_runtime)
    target_link_libraries(aether_selector_edge_children_test PRIVATE AetherUI::Core)
    add_test(NAME aether.selector-edge-children COMMAND aether_selector_edge_children_test)

    # Timing is opt-in; correctness and deterministic work counts stay in the harness.
    add_executable(aether_selector_edge_children_benchmark EXCLUDE_FROM_ALL
        tests/benchmark_selector_edge_children.cpp
        src/style_runtime/selector_parser.cpp src/style_runtime/selector_matcher.cpp)
    target_include_directories(aether_selector_edge_children_benchmark PRIVATE include src/style_runtime)
    target_link_libraries(aether_selector_edge_children_benchmark PRIVATE AetherUI::Core)

    # Generated content must never change the logical DOM used by selectors.
    add_executable(aether_generated_selector_metamorphic_test tests/test_generated_selector_metamorphic.cpp)
    target_link_libraries(aether_generated_selector_metamorphic_test PRIVATE AetherUI::Core)
    add_test(NAME aether.generated-selector-metamorphic COMMAND aether_generated_selector_metamorphic_test)

    add_executable(aether_generated_selector_origin_test tests/test_generated_selector_origin.cpp)
    target_link_libraries(aether_generated_selector_origin_test PRIVATE AetherUI::Core)
    add_test(NAME aether.generated-selector-origin COMMAND aether_generated_selector_origin_test)

    add_executable(aether_generated_selector_lifecycle_test tests/test_generated_selector_lifecycle.cpp)
    target_link_libraries(aether_generated_selector_lifecycle_test PRIVATE AetherUI::Core)
    add_test(NAME aether.generated-selector-lifecycle COMMAND aether_generated_selector_lifecycle_test)

    add_executable(aether_generated_selector_display_list_test tests/test_generated_selector_display_list.cpp)
    target_link_libraries(aether_generated_selector_display_list_test PRIVATE AetherUI::Core)
    add_test(NAME aether.generated-selector-display-list COMMAND aether_generated_selector_display_list_test)

    add_executable(aether_visibility_test tests/test_visibility.cpp)
    target_link_libraries(aether_visibility_test PRIVATE AetherUI::Core)
    add_test(NAME aether.visibility COMMAND aether_visibility_test)

    add_executable(aether_style_impact_test tests/test_style_impact.cpp)
    target_link_libraries(aether_style_impact_test PRIVATE AetherUI::Core)
    add_test(NAME aether.style-impact COMMAND aether_style_impact_test)

    add_executable(aether_css_variable_strings_test tests/test_css_variable_strings.cpp src/style_runtime/css_variable_tokens.cpp src/style_runtime/variable_resolver.cpp)
    target_include_directories(aether_css_variable_strings_test PRIVATE src)
    target_link_libraries(aether_css_variable_strings_test PRIVATE AetherUI::Core)
    add_test(NAME aether.css-variable-strings COMMAND aether_css_variable_strings_test)

    add_executable(aether_generated_content_escapes_test tests/test_generated_content_escapes.cpp)
    target_link_libraries(aether_generated_content_escapes_test PRIVATE AetherUI::Core)
    add_test(NAME aether.generated-content-escapes COMMAND aether_generated_content_escapes_test)

    # P0-09 phase 2: @font-face face table, selection, used family (private header, same sources as the variable-string test).
    add_executable(aether_font_face_table_test tests/test_font_face_table.cpp src/style_runtime/css_variable_tokens.cpp)
    target_include_directories(aether_font_face_table_test PRIVATE src)
    target_link_libraries(aether_font_face_table_test PRIVATE AetherUI::Core)
    add_test(NAME aether.font-face-table COMMAND aether_font_face_table_test)
    add_executable(aether_font_face_diagnostics_test tests/test_font_face_diagnostics.cpp src/style_runtime/css_variable_tokens.cpp)
    target_include_directories(aether_font_face_diagnostics_test PRIVATE src)
    target_link_libraries(aether_font_face_diagnostics_test PRIVATE AetherUI::Core)
    add_test(NAME aether.font-face-diagnostics COMMAND aether_font_face_diagnostics_test)
    add_executable(aether_font_face_src_parse_test tests/test_font_face_src_parse.cpp src/style_runtime/css_variable_tokens.cpp)
    target_include_directories(aether_font_face_src_parse_test PRIVATE src)
    target_link_libraries(aether_font_face_src_parse_test PRIVATE AetherUI::Core)
    add_test(NAME aether.font-face-src-parse COMMAND aether_font_face_src_parse_test)

    # Token equivalence and deterministic work-limit tests stay private.
    add_executable(aether_css_variable_boundaries_test tests/test_css_variable_boundaries.cpp
        src/style_runtime/css_variable_tokens.cpp src/style_runtime/variable_resolver.cpp)
    target_include_directories(aether_css_variable_boundaries_test PRIVATE include src)
    target_link_libraries(aether_css_variable_boundaries_test PRIVATE AetherUI::Core)
    add_test(NAME aether.css-variable-boundaries COMMAND aether_css_variable_boundaries_test)

    add_executable(aether_css_calc_trivia_test tests/test_css_calc_trivia.cpp)
    target_link_libraries(aether_css_calc_trivia_test PRIVATE AetherUI::Core)
    add_test(NAME aether.css-calc-trivia COMMAND aether_css_calc_trivia_test)

    add_executable(aether_pending_declaration_syntax_test
        tests/test_pending_declaration_syntax.cpp src/style_runtime/css_variable_tokens.cpp)
    target_include_directories(aether_pending_declaration_syntax_test PRIVATE src/style_runtime)
    add_test(NAME aether.pending-declaration-syntax COMMAND aether_pending_declaration_syntax_test)

    add_executable(aether_shorthand_compiler_test tests/test_shorthand_compiler.cpp
        src/style_runtime/style_source_compiler.cpp src/style_runtime/selector_parser.cpp
        src/style_runtime/media_condition.cpp src/style_runtime/css_variable_tokens.cpp
        src/css/css_length.cpp src/css/linear_gradient.cpp)
    target_include_directories(aether_shorthand_compiler_test PRIVATE src/style_runtime)
    target_compile_definitions(aether_shorthand_compiler_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_shorthand_compiler_test PRIVATE AetherUI::Core)
    add_test(NAME aether.shorthand-compiler COMMAND aether_shorthand_compiler_test)

    add_executable(aether_shorthand_atomicity_test tests/test_shorthand_atomicity.cpp)
    target_link_libraries(aether_shorthand_atomicity_test PRIVATE AetherUI::Core)
    add_test(NAME aether.shorthand-atomicity COMMAND aether_shorthand_atomicity_test)

    add_executable(aether_shorthand_var_test tests/test_shorthand_var.cpp)
    target_include_directories(aether_shorthand_var_test PRIVATE src)
    target_link_libraries(aether_shorthand_var_test PRIVATE AetherUI::Core)
    add_test(NAME aether.shorthand-var COMMAND aether_shorthand_var_test)

    add_executable(aether_render_plan_test tests/test_render_plan.cpp)
    target_link_libraries(aether_render_plan_test PRIVATE AetherUI::Core)
    add_test(NAME aether.render-plan COMMAND aether_render_plan_test)

    add_executable(aether_layout_ownership_test tests/test_layout_ownership.cpp src/layout/layout_box.cpp src/css/computed_style.cpp
        src/css/frozen_style.cpp src/css/frozen_c_string.cpp src/css/style_map_version.cpp)
    target_include_directories(aether_layout_ownership_test PRIVATE src/layout include)
    target_link_libraries(aether_layout_ownership_test PRIVATE AetherUI::Core)
    add_test(NAME aether.layout-ownership COMMAND aether_layout_ownership_test)

    add_executable(aether_current_color_test tests/test_current_color.cpp)
    target_link_libraries(aether_current_color_test PRIVATE AetherUI::Core)
    add_test(NAME aether.current-color COMMAND aether_current_color_test)

    add_executable(aether_transforms_test tests/test_transforms.cpp src/css/transforms.cpp src/rendering/transform_matrix.cpp src/style_runtime/css_variable_tokens.cpp src/css/css_length.cpp)
    target_compile_definitions(aether_transforms_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_transforms_test PRIVATE AetherUI::Core)
    target_include_directories(aether_transforms_test PRIVATE src/css src/rendering)
    add_test(NAME aether.transforms COMMAND aether_transforms_test)

    add_executable(aether_transform_origin_parser_test tests/test_transform_origin_parser.cpp
        src/css/transforms.cpp src/rendering/transform_matrix.cpp
        src/style_runtime/css_variable_tokens.cpp src/css/css_length.cpp)
    target_compile_definitions(aether_transform_origin_parser_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_include_directories(aether_transform_origin_parser_test PRIVATE src/css src/rendering)
    target_link_libraries(aether_transform_origin_parser_test PRIVATE AetherUI::Core)
    add_test(NAME aether.transform-origin-parser COMMAND aether_transform_origin_parser_test)

    add_executable(aether_transform_origin_runtime_test tests/test_transform_origin_runtime.cpp)
    target_link_libraries(aether_transform_origin_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.transform-origin-runtime COMMAND aether_transform_origin_runtime_test)

    add_executable(aether_transform_parser_test tests/test_transform_parser.cpp
        src/css/transforms.cpp src/style_runtime/css_variable_tokens.cpp src/css/css_length.cpp)
    target_compile_definitions(aether_transform_parser_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_include_directories(aether_transform_parser_test PRIVATE src/css)
    target_link_libraries(aether_transform_parser_test PRIVATE AetherUI::Core)
    add_test(NAME aether.transform-parser COMMAND aether_transform_parser_test)

    add_executable(aether_transform_runtime_test tests/test_transform_runtime.cpp)
    target_link_libraries(aether_transform_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.transform-runtime COMMAND aether_transform_runtime_test)

    add_executable(aether_transform_locale_test tests/test_transform_locale.cpp
        src/css/transforms.cpp src/style_runtime/css_variable_tokens.cpp src/css/css_length.cpp)
    target_compile_definitions(aether_transform_locale_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
    target_link_libraries(aether_transform_locale_test PRIVATE AetherUI::Core)
    add_test(NAME aether.transform-locale COMMAND aether_transform_locale_test)
    set_tests_properties(aether.transform-locale PROPERTIES RUN_SERIAL TRUE)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(aether_transform_locale_failure_test tests/test_transform_locale_failure.cpp
            src/css/transforms.cpp src/style_runtime/css_variable_tokens.cpp src/css/css_length.cpp)
        target_compile_definitions(aether_transform_locale_failure_test PRIVATE AETHER_CSS_NUMERIC_ONLY)
        target_link_libraries(aether_transform_locale_failure_test PRIVATE AetherUI::Core)
        target_link_options(aether_transform_locale_failure_test PRIVATE
            "-Wl,--wrap=newlocale" "-Wl,--wrap=freelocale" "-Wl,--wrap=strtof_l"
            "-Wl,--wrap=strtod_l" "-Wl,--wrap=strtof" "-Wl,--wrap=strtod")
        add_test(NAME aether.transform-locale-failure COMMAND aether_transform_locale_failure_test)
    endif()

    add_executable(aether_table_layout_test tests/test_table_layout.cpp src/layout/table_layout.cpp)
    target_include_directories(aether_table_layout_test PRIVATE src/layout)
    add_test(NAME aether.table-layout COMMAND aether_table_layout_test)

    add_executable(aether_table_cell_final_contract_test tests/test_table_cell_final_contract.cpp)
    target_link_libraries(aether_table_cell_final_contract_test PRIVATE AetherUI::Core)
    add_test(NAME aether.table-cell-final-contract COMMAND aether_table_cell_final_contract_test)

    add_executable(aether_table_cell_final_height_test tests/test_table_cell_final_height.cpp)
    target_link_libraries(aether_table_cell_final_height_test PRIVATE AetherUI::Core)
    add_test(NAME aether.table-cell-final-height COMMAND aether_table_cell_final_height_test)

    add_executable(aether_table_layout_integration_test tests/test_table_layout_integration.cpp)
    target_link_libraries(aether_table_layout_integration_test PRIVATE AetherUI::Core)
    add_test(NAME aether.table-layout-integration COMMAND aether_table_layout_integration_test)

    add_executable(aether_relative_percentages_test tests/test_relative_percentages.cpp)
    target_link_libraries(aether_relative_percentages_test PRIVATE AetherUI::Core)
    add_test(NAME aether.relative-percentages COMMAND aether_relative_percentages_test)

    add_executable(aether_fixed_viewport_test tests/test_fixed_viewport.cpp
        src/css/style_freeze.cpp src/css/frozen_c_string.cpp src/css/frozen_node_record.cpp
        src/css/immutable_style_backing.cpp src/css/style_map_version.cpp)
    target_include_directories(aether_fixed_viewport_test PRIVATE src)
    target_link_libraries(aether_fixed_viewport_test PRIVATE AetherUI::Core)
    add_test(NAME aether.fixed-viewport COMMAND aether_fixed_viewport_test)

    add_executable(aether_transition_runtime_test tests/test_transition_runtime.cpp)
    target_include_directories(aether_transition_runtime_test PRIVATE src)
    target_link_libraries(aether_transition_runtime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.transition-runtime COMMAND aether_transition_runtime_test)

    # This contract target must build before/without Core: the module owns its
    # parse/apply behavior, not the DOM, cascade, or global property catalog.
    add_executable(aether_transition_property_module_test
        tests/test_transition_property_module.cpp
        src/style_runtime/transition_properties.cpp
        src/style_runtime/css_variable_tokens.cpp)
    target_include_directories(aether_transition_property_module_test PRIVATE include src/style_runtime)
    target_compile_features(aether_transition_property_module_test PRIVATE cxx_std_20)
    add_test(NAME aether.transition-property-module COMMAND aether_transition_property_module_test)

    # Each private header must compile as the sole include in its own TU.
    set(transition_header_checks)
    foreach(header transition_properties_internal style_property_registry_internal
            style_string_utils_internal builtin_property_parse_utils)
        set(check_source "${CMAKE_CURRENT_BINARY_DIR}/transition_header_${header}.cpp")
        file(WRITE "${check_source}" "#include \"${header}.h\"\n")
        list(APPEND transition_header_checks "${check_source}")
    endforeach()
    add_library(aether_transition_property_headers_test OBJECT ${transition_header_checks})
    target_include_directories(aether_transition_property_headers_test PRIVATE include src/style_runtime)
    target_compile_features(aether_transition_property_headers_test PRIVATE cxx_std_20)
    add_dependencies(aether_transition_property_module_test aether_transition_property_headers_test)

    add_executable(aether_transition_property_pipeline_test tests/test_transition_property_pipeline.cpp)
    target_link_libraries(aether_transition_property_pipeline_test PRIVATE AetherUI::Core)
    add_test(NAME aether.transition-property-pipeline COMMAND aether_transition_property_pipeline_test)

    add_executable(aether_paint_context_test tests/test_paint_context.cpp)
    target_link_libraries(aether_paint_context_test PRIVATE AetherUI::Core)
    add_test(NAME aether.paint-context COMMAND aether_paint_context_test)

    add_executable(aether_ua_stylesheet_test tests/test_ua_stylesheet.cpp)
    target_link_libraries(aether_ua_stylesheet_test PRIVATE AetherUI::Core)
    add_test(NAME aether.ua-stylesheet COMMAND aether_ua_stylesheet_test)

    add_executable(aether_ua_html_defaults_test tests/test_ua_html_defaults.cpp)
    target_link_libraries(aether_ua_html_defaults_test PRIVATE AetherUI::Core)
    add_test(NAME aether.ua-html-defaults COMMAND aether_ua_html_defaults_test)

    add_executable(aether_ua_c_defaults_test tests/test_ua_c_defaults.cpp)
    target_link_libraries(aether_ua_c_defaults_test PRIVATE AetherUI::Core)
    add_test(NAME aether.ua-c-defaults COMMAND aether_ua_c_defaults_test)

    add_executable(aether_ua_cb_blockify_test tests/test_ua_cb_blockify.cpp)
    target_link_libraries(aether_ua_cb_blockify_test PRIVATE AetherUI::Core)
    add_test(NAME aether.ua-cb-blockify COMMAND aether_ua_cb_blockify_test)

    add_executable(aether_ua_cb_checkable_test tests/test_ua_cb_checkable.cpp)
    target_link_libraries(aether_ua_cb_checkable_test PRIVATE AetherUI::Core)
    add_test(NAME aether.ua-cb-checkable COMMAND aether_ua_cb_checkable_test)

    add_executable(aether_computed_custom_property_scope_test tests/test_computed_custom_property_scope.cpp
        src/style_runtime/custom_property_scope.cpp src/style_runtime/variable_resolver.cpp
        src/style_runtime/css_variable_tokens.cpp)
    target_include_directories(aether_computed_custom_property_scope_test PRIVATE include)
    add_test(NAME aether.computed-custom-property-scope COMMAND aether_computed_custom_property_scope_test)

    add_executable(aether_inherited_custom_properties_test tests/test_inherited_custom_properties.cpp)
    target_link_libraries(aether_inherited_custom_properties_test PRIVATE AetherUI::Core)
    if(MSVC)
        target_compile_options(aether_computed_custom_property_scope_test PRIVATE /utf-8)
        target_compile_options(aether_inherited_custom_properties_test PRIVATE /utf-8)
    endif()
    add_test(NAME aether.inherited-custom-properties COMMAND aether_inherited_custom_properties_test)

    add_executable(aether_custom_property_case_test tests/test_custom_property_case.cpp)
    target_link_libraries(aether_custom_property_case_test PRIVATE AetherUI::Core)
    if(MSVC)
        target_compile_options(aether_custom_property_case_test PRIVATE /utf-8)
    endif()
    add_test(NAME aether.custom-property-case COMMAND aether_custom_property_case_test)

    add_executable(aether_important_tokens_test
        tests/test_important_tokens.cpp
        src/style_runtime/css_variable_tokens.cpp)
    target_include_directories(aether_important_tokens_test PRIVATE src/style_runtime)
    target_compile_features(aether_important_tokens_test PRIVATE cxx_std_20)
    add_test(NAME aether.important-tokens COMMAND aether_important_tokens_test)

    add_executable(aether_important_test tests/test_important.cpp)
    target_link_libraries(aether_important_test PRIVATE AetherUI::Core)
    add_test(NAME aether.important COMMAND aether_important_test)

    add_executable(aether_style_map_lifetime_test tests/test_style_map_lifetime.cpp)
    target_link_libraries(aether_style_map_lifetime_test PRIVATE AetherUI::Core)
    add_test(NAME aether.style-map-lifetime COMMAND aether_style_map_lifetime_test)
endif()

set(AETHERUI_INSTALL_CMAKEDIR
    "${CMAKE_INSTALL_LIBDIR}/cmake/AetherUI"
    CACHE STRING "Install location for AetherUI CMake package files"
)

install(
    TARGETS aether_core
    EXPORT AetherUITargets
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
)

install(
    DIRECTORY include/
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    FILES_MATCHING PATTERN "*.h"
)

configure_package_config_file(
    cmake/AetherUIConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/AetherUIConfig.cmake"
    INSTALL_DESTINATION "${AETHERUI_INSTALL_CMAKEDIR}"
)

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/AetherUIConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMinorVersion
)

install(
    EXPORT AetherUITargets
    FILE AetherUITargets.cmake
    NAMESPACE AetherUI::
    DESTINATION "${AETHERUI_INSTALL_CMAKEDIR}"
)

install(
    FILES
        "${CMAKE_CURRENT_BINARY_DIR}/AetherUIConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/AetherUIConfigVersion.cmake"
    DESTINATION "${AETHERUI_INSTALL_CMAKEDIR}"
)

file(
    RELATIVE_PATH AETHERUI_PKGCONFIG_PREFIX_RELATIVE
    "${CMAKE_CURRENT_BINARY_DIR}/${CMAKE_INSTALL_LIBDIR}/pkgconfig"
    "${CMAKE_CURRENT_BINARY_DIR}"
)

configure_file(
    cmake/aetherui-core.pc.in
    "${CMAKE_CURRENT_BINARY_DIR}/aetherui-core.pc"
    @ONLY
)

install(
    FILES "${CMAKE_CURRENT_BINARY_DIR}/aetherui-core.pc"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig"
)

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_contextual_abi_test tests/test_contextual_abi.c)
    set_target_properties(aether_contextual_abi_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_contextual_abi_test PRIVATE AetherUI::Core)
    add_test(NAME aether.contextual-abi COMMAND aether_contextual_abi_test)
    foreach(measure_test measure_computed contextual_used_geometry style_revisions_atomic contextual_transition_frame contextual_rotated_clip)
        add_executable(aether_${measure_test}_test tests/test_${measure_test}.cpp)
        target_include_directories(aether_${measure_test}_test PRIVATE src)
        target_link_libraries(aether_${measure_test}_test PRIVATE AetherUI::Core)
        add_test(NAME aether.${measure_test} COMMAND aether_${measure_test}_test)
    endforeach()
    add_executable(aether_border_width_initial_test tests/test_border_width_initial.cpp)
    target_include_directories(aether_border_width_initial_test PRIVATE src)
    target_link_libraries(aether_border_width_initial_test PRIVATE AetherUI::Core)
    add_test(NAME aether.border-width-initial COMMAND aether_border_width_initial_test)
    add_executable(aether_margin_collapse_parity_test tests/test_margin_collapse_parity.cpp)
    target_link_libraries(aether_margin_collapse_parity_test PRIVATE AetherUI::Core)
    add_test(NAME aether.margin-collapse-parity COMMAND aether_margin_collapse_parity_test)
    add_executable(aether_text_measure_normal_lh_test tests/test_text_measure_normal_lh.cpp)
    target_include_directories(aether_text_measure_normal_lh_test PRIVATE src)
    target_link_libraries(aether_text_measure_normal_lh_test PRIVATE AetherUI::Core)
    add_test(NAME aether.text-measure-normal-lh COMMAND aether_text_measure_normal_lh_test)
    add_executable(aether_inline_atomic_baseline_test tests/test_inline_atomic_baseline.cpp)
    target_include_directories(aether_inline_atomic_baseline_test PRIVATE src)
    target_link_libraries(aether_inline_atomic_baseline_test PRIVATE AetherUI::Core)
    add_test(NAME aether.inline-atomic-baseline COMMAND aether_inline_atomic_baseline_test)
    add_executable(aether_inline_flex_test tests/test_inline_flex.cpp)
    target_include_directories(aether_inline_flex_test PRIVATE src)
    target_link_libraries(aether_inline_flex_test PRIVATE AetherUI::Core)
    add_test(NAME aether.inline-flex COMMAND aether_inline_flex_test)
    # P0-05b: flex align-items/self:baseline, justify-content space-around/evenly, flex-wrap align-content (Chrome 159 numbers).
    # TEXT-EDIT P1 (ABI 0.50): Blink grapheme / backspace state machines, the editing model, geometry, ABI and builder paint.
    set(text_edit_sources src/editing/text_properties.cpp src/editing/text_segmentation.cpp src/editing/text_edit.cpp src/editing/text_edit_geometry.cpp)
    foreach(text_edit_pure_test boundaries model geometry)
        add_executable(aether_text_edit_${text_edit_pure_test}_test tests/test_text_edit_${text_edit_pure_test}.cpp ${text_edit_sources})
        target_include_directories(aether_text_edit_${text_edit_pure_test}_test PRIVATE src)
        add_test(NAME aether.text-edit-${text_edit_pure_test} COMMAND aether_text_edit_${text_edit_pure_test}_test)
    endforeach()
    add_executable(aether_text_edit_abi_test tests/test_text_edit_abi.c)
    set_target_properties(aether_text_edit_abi_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_text_edit_abi_test PRIVATE AetherUI::Core)
    add_test(NAME aether.text-edit-abi COMMAND aether_text_edit_abi_test)
    add_executable(aether_text_edit_paint_test tests/test_text_edit_paint.cpp)
    target_include_directories(aether_text_edit_paint_test PRIVATE src)
    target_link_libraries(aether_text_edit_paint_test PRIVATE AetherUI::Core)
    add_test(NAME aether.text-edit-paint COMMAND aether_text_edit_paint_test)
    # P0-06: long-text breaking (overflow-wrap / word-wrap / word-break).
    add_executable(aether_text_break_helper_test tests/test_text_break_helper.cpp src/layout/inline_break.cpp)
    target_include_directories(aether_text_break_helper_test PRIVATE src)
    add_test(NAME aether.text-break-helper COMMAND aether_text_break_helper_test)
    foreach(text_break_test layout intrinsic)
        add_executable(aether_text_break_${text_break_test}_test tests/test_text_break_${text_break_test}.cpp src/layout/inline_break.cpp)
        target_include_directories(aether_text_break_${text_break_test}_test PRIVATE src)
        target_link_libraries(aether_text_break_${text_break_test}_test PRIVATE AetherUI::Core)
        add_test(NAME aether.text-break-${text_break_test} COMMAND aether_text_break_${text_break_test}_test)
    endforeach()
    # P0-06b phase 1: Chrome-parity line-break opportunities (hyphens, `?`, CJK, em dash, ZWSP). Pure helper + engine rows.
    add_executable(aether_line_break_helper_test tests/test_line_break_helper.cpp src/layout/line_break.cpp src/layout/inline_break.cpp)
    target_include_directories(aether_line_break_helper_test PRIVATE src)
    target_compile_definitions(aether_line_break_helper_test PRIVATE AETHER_LB_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
    add_test(NAME aether.line-break-helper COMMAND aether_line_break_helper_test)
    foreach(text_wrap_test layout intrinsic budget)
        add_executable(aether_text_wrap_${text_wrap_test}_test tests/test_text_wrap_${text_wrap_test}.cpp)
        target_include_directories(aether_text_wrap_${text_wrap_test}_test PRIVATE src)
        target_link_libraries(aether_text_wrap_${text_wrap_test}_test PRIVATE AetherUI::Core)
        target_compile_definitions(aether_text_wrap_${text_wrap_test}_test PRIVATE AETHER_LB_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
        add_test(NAME aether.text-wrap-${text_wrap_test} COMMAND aether_text_wrap_${text_wrap_test}_test)
    endforeach()
    # FCF: auto cross size of a non-stretched column flex item is fit-content (Blink length_utils.cc:560-575).
    add_executable(aether_flex_column_fit_test tests/test_flex_column_fit.cpp)
    target_include_directories(aether_flex_column_fit_test PRIVATE src)
    target_link_libraries(aether_flex_column_fit_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-column-fit COMMAND aether_flex_column_fit_test)
    add_executable(aether_text_break_bridge_test tests/test_text_break_bridge.cpp)
    target_link_libraries(aether_text_break_bridge_test PRIVATE AetherUI::Core)
    add_test(NAME aether.text-break-bridge COMMAND aether_text_break_bridge_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")

    # P0-07: text-overflow: ellipsis (layout through all three line builders; parse test is registered with the style runtime tests).
    add_executable(aether_text_overflow_layout_test tests/test_text_overflow_layout.cpp)
    target_include_directories(aether_text_overflow_layout_test PRIVATE src)
    target_link_libraries(aether_text_overflow_layout_test PRIVATE AetherUI::Core)
    add_test(NAME aether.text-overflow-layout COMMAND aether_text_overflow_layout_test)

    # TYP-01: letter-spacing (ABI 0.46): cascade, engine-side measurement, wrapping, intrinsic sizes, ellipsis, paint payloads.
    add_executable(aether_letter_spacing_test tests/test_letter_spacing.cpp src/layout/inline_break.cpp)
    target_include_directories(aether_letter_spacing_test PRIVATE src)
    target_link_libraries(aether_letter_spacing_test PRIVATE AetherUI::Core)
    add_test(NAME aether.letter-spacing COMMAND aether_letter_spacing_test)

    # LAYOUT-FIT-EPS: soft-wrap fit decisions use Chrome's LayoutUnit slack (line_fit_limit); flex-wrap has none (pinned).
    add_executable(aether_layout_fit_eps_test tests/test_layout_fit_eps.cpp src/layout/inline_break.cpp)
    target_include_directories(aether_layout_fit_eps_test PRIVATE src)
    target_link_libraries(aether_layout_fit_eps_test PRIVATE AetherUI::Core)
    add_test(NAME aether.layout-fit-eps COMMAND aether_layout_fit_eps_test)

    add_executable(aether_flex_baseline_test tests/test_flex_baseline.cpp)
    target_include_directories(aether_flex_baseline_test PRIVATE src)
    target_link_libraries(aether_flex_baseline_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-baseline COMMAND aether_flex_baseline_test)

    # P0-04: CSS grid. Parse/sidecar (public ABI + frozen measures) and layout (Chrome-measured numbers).
    add_executable(aether_grid_parse_test tests/test_grid_parse.cpp)
    target_include_directories(aether_grid_parse_test PRIVATE src)
    target_link_libraries(aether_grid_parse_test PRIVATE AetherUI::Core)
    add_test(NAME aether.grid-parse COMMAND aether_grid_parse_test)
    add_executable(aether_grid_layout_test tests/test_grid_layout.cpp)
    target_include_directories(aether_grid_layout_test PRIVATE src)
    target_link_libraries(aether_grid_layout_test PRIVATE AetherUI::Core)
    add_test(NAME aether.grid-layout COMMAND aether_grid_layout_test)
    # GRID-FLEX-01: flex container as a grid item in a content-measured row (layout status -2).
    add_executable(aether_grid_flex_item_test tests/test_grid_flex_item.cpp)
    target_include_directories(aether_grid_flex_item_test PRIVATE src)
    target_link_libraries(aether_grid_flex_item_test PRIVATE AetherUI::Core)
    add_test(NAME aether.grid-flex-item COMMAND aether_grid_flex_item_test)
    add_executable(aether_inline_span_strut_test tests/test_inline_span_strut.cpp)
    target_include_directories(aether_inline_span_strut_test PRIVATE src)
    target_link_libraries(aether_inline_span_strut_test PRIVATE AetherUI::Core)
    add_test(NAME aether.inline-span-strut COMMAND aether_inline_span_strut_test)
    # V1a: inline vertical-align against Chrome 159 rows (exact LayoutUnit arithmetic) and the forced legacy path.
    add_executable(aether_valign_inline_test tests/test_valign_inline.cpp)
    target_include_directories(aether_valign_inline_test PRIVATE src)
    target_link_libraries(aether_valign_inline_test PRIVATE AetherUI::Core)
    add_test(NAME aether.valign-inline COMMAND aether_valign_inline_test)
    add_executable(aether_valign_paths_test tests/test_valign_paths.cpp)
    target_include_directories(aether_valign_paths_test PRIVATE src)
    target_link_libraries(aether_valign_paths_test PRIVATE AetherUI::Core)
    add_test(NAME aether.valign-paths COMMAND aether_valign_paths_test)
    # INL-01a: horizontal margin/border/padding of non-atomic inline elements in line layout (Chrome-measured rows).
    add_executable(aether_inline_edges_test tests/test_inline_edges.cpp)
    target_include_directories(aether_inline_edges_test PRIVATE src)
    target_link_libraries(aether_inline_edges_test PRIVATE AetherUI::Core)
    add_test(NAME aether.inline-edges COMMAND aether_inline_edges_test)
    add_executable(aether_inline_fragments_test tests/test_inline_fragments.cpp)
    target_include_directories(aether_inline_fragments_test PRIVATE src)
    target_link_libraries(aether_inline_fragments_test PRIVATE AetherUI::Core)
    add_test(NAME aether.inline-fragments COMMAND aether_inline_fragments_test)
    add_executable(aether_contextual_paint_geometry_test tests/test_contextual_paint_geometry.cpp
        src/rendering/background_image_geometry.cpp src/rendering/border_painter.cpp
        src/css/border_radii.cpp src/style_runtime/css_variable_tokens.cpp)
    target_include_directories(aether_contextual_paint_geometry_test PRIVATE src)
    target_link_libraries(aether_contextual_paint_geometry_test PRIVATE AetherUI::Core)
    add_test(NAME aether.contextual-paint-geometry COMMAND aether_contextual_paint_geometry_test)
    add_executable(aether_contextual_transitions_test tests/test_contextual_transitions.cpp src/layout/layout_scroll.cpp src/rendering/transform_matrix.cpp
        src/layout/layout_box.cpp src/css/style_resolver.cpp src/css/style_map_version.cpp
        src/css/computed_style.cpp src/css/style_c_export.cpp src/css/frozen_style.cpp src/css/frozen_c_string.cpp
        src/css/frozen_node_record.cpp src/css/immutable_style_backing.cpp)
    target_include_directories(aether_contextual_transitions_test PRIVATE src)
    target_link_libraries(aether_contextual_transitions_test PRIVATE AetherUI::Core)
    add_test(NAME aether.contextual-transitions COMMAND aether_contextual_transitions_test)
endif()

if(AETHERUI_BUILD_TESTS AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(aether_style_malloc_atomic_test tests/test_style_malloc_atomic.cpp)
    target_link_libraries(aether_style_malloc_atomic_test PRIVATE AetherUI::Core)
    add_test(NAME aether.style-malloc-atomic COMMAND aether_style_malloc_atomic_test)
    set_tests_properties(aether.style-malloc-atomic PROPERTIES SKIP_RETURN_CODE 77)
    # malloc-backed list copies are separate failure boundaries from operator new.
    # Link actual core objects so --wrap reaches internal allocations too.
    get_target_property(contextual_malloc_core_sources aether_core SOURCES)
    add_executable(aether_contextual_geometry_malloc_test
        tests/test_contextual_geometry_malloc.cpp ${contextual_malloc_core_sources})
    target_include_directories(aether_contextual_geometry_malloc_test PRIVATE include src)
    target_compile_definitions(aether_contextual_geometry_malloc_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_contextual_geometry_malloc_test PRIVATE -ffp-contract=off)
    target_link_options(aether_contextual_geometry_malloc_test PRIVATE -Wl,--wrap=malloc)
    add_test(NAME aether.contextual-geometry-malloc COMMAND aether_contextual_geometry_malloc_test)
endif()

if(AETHERUI_BUILD_TESTS)
    # These white-box dispatcher tests compile their real registry locally.
    # Its immutable parent readers stay private rather than expanding the ABI.
    foreach(reader_test aether_flex_number_registry_test aether_background_position_parser_test aether_gradient_boundary_dispatch_test aether_transform_origin_dispatch_test
            aether_transform_dispatch_test aether_measure_property_scratch_test)
        target_sources(${reader_test} PRIVATE src/css/computed_style.cpp src/css/frozen_style.cpp src/css/frozen_c_string.cpp
            src/css/frozen_measure_read.cpp src/css/style_freeze.cpp
            src/style_runtime/frozen_runtime_metadata.cpp)
    endforeach()
    if(TARGET aether_gradient_angle_failure_test)
        target_sources(aether_gradient_angle_failure_test PRIVATE
            src/css/computed_style.cpp src/css/frozen_style.cpp src/css/frozen_c_string.cpp
            src/css/frozen_measure_read.cpp src/css/style_freeze.cpp
            src/style_runtime/frozen_runtime_metadata.cpp)
    endif()
    foreach(string_reader_test aether_shorthand_var_test aether_style_map_lifetime_test aether_measure_computed_test
            aether_style_revisions_atomic_test)
        target_sources(${string_reader_test} PRIVATE src/css/frozen_c_string.cpp)
    endforeach()
    add_executable(aether_frozen_paint_kernel_readers_test tests/test_frozen_paint_kernel_readers.cpp
        src/rendering/transform_matrix.cpp src/rendering/stacking.cpp src/rendering/border_painter.cpp
        src/css/linear_gradient.cpp src/css/border_radii.cpp src/style_runtime/css_variable_tokens.cpp)
    target_include_directories(aether_frozen_paint_kernel_readers_test PRIVATE include src)
    target_link_libraries(aether_frozen_paint_kernel_readers_test PRIVATE AetherUI::Core)
    add_test(NAME aether.frozen-paint-kernel-readers COMMAND aether_frozen_paint_kernel_readers_test)
    add_executable(aether_frozen_paint_callback_pins_test tests/test_frozen_paint_callback_pins.cpp)
    target_link_libraries(aether_frozen_paint_callback_pins_test PRIVATE AetherUI::Core)
    add_test(NAME aether.frozen-paint-callback-pins COMMAND aether_frozen_paint_callback_pins_test)
    get_target_property(immutable_layout_core_sources aether_core SOURCES)
    add_executable(aether_layout_immutable_consumers_test tests/test_layout_immutable_consumers.cpp
        ${immutable_layout_core_sources})
    target_include_directories(aether_layout_immutable_consumers_test PRIVATE include src)
    target_compile_definitions(aether_layout_immutable_consumers_test PRIVATE AETHER_EXPORTS)
    if(NOT MSVC)
        target_compile_options(aether_layout_immutable_consumers_test PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME aether.layout-immutable-consumers COMMAND aether_layout_immutable_consumers_test)

    # Share authentic core objects between these private tests. Direct object
    # linkage enables internal assertions and process-local allocation failure
    # injection without expanding the installed ABI.
    add_library(aether_flex_text_test_core OBJECT ${immutable_layout_core_sources})
    target_include_directories(aether_flex_text_test_core PRIVATE include src)
    target_compile_definitions(aether_flex_text_test_core PRIVATE AETHER_EXPORTS)
    # The semantic classifier is private. Reuse authentic core objects so its
    # allocation check and exhaustive inventory do not expand the public ABI.
    # inventory20 preserves the original cases and covers the twentieth sidecar.
    # Keep original19 unchanged for the historical checkpoint recipe.
    add_executable(aether_style_diff_classifier_test tests/test_style_diff_classifier_inventory20.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_style_diff_classifier_test PRIVATE include src)
    target_compile_definitions(aether_style_diff_classifier_test PRIVATE AETHER_EXPORTS)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(aether_style_diff_classifier_test PRIVATE AETHER_DIFF_WRAP_MALLOC)
        target_link_options(aether_style_diff_classifier_test PRIVATE "-Wl,--wrap=malloc")
    endif()
    add_test(NAME aether.style-diff-classifier COMMAND aether_style_diff_classifier_test)
    add_executable(aether_style_diff_catalog_test tests/test_style_diff_catalog.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_style_diff_catalog_test PRIVATE include src)
    target_compile_definitions(aether_style_diff_catalog_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.style-diff-catalog COMMAND aether_style_diff_catalog_test)
    # P0-06: parse/cascade/inheritance of overflow-wrap, word-wrap and word-break reads the private measure sidecar.
    add_executable(aether_text_break_parse_test tests/test_text_break_parse.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_text_break_parse_test PRIVATE include src)
    target_compile_definitions(aether_text_break_parse_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.text-break-parse COMMAND aether_text_break_parse_test)
    # P0-07: text-overflow parsing / cascade / non-inheritance reads the private measure sidecar.
    add_executable(aether_text_overflow_parse_test tests/test_text_overflow_parse.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_text_overflow_parse_test PRIVATE include src)
    target_compile_definitions(aether_text_overflow_parse_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.text-overflow-parse COMMAND aether_text_overflow_parse_test)
    # TABLES S0: border-collapse / border-spacing parsing, cascade and inheritance read the private measure sidecar.
    add_executable(aether_table_style_parse_test tests/test_table_style_parse.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_table_style_parse_test PRIVATE include src)
    target_compile_definitions(aether_table_style_parse_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.table-style-parse COMMAND aether_table_style_parse_test)
    # V1a (ABI 0.48): aether_layout_set_font_metrics, capability bit 12, the engine helper (cache, fallbacks) reads private layout state.
    add_executable(aether_font_metrics_abi_test tests/test_font_metrics_abi.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_font_metrics_abi_test PRIVATE include src)
    target_compile_definitions(aether_font_metrics_abi_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.font-metrics-abi COMMAND aether_font_metrics_abi_test)
    # V1a: vertical-align parsing / cascade / non-inheritance / UA sub+sup read the private measure sidecar.
    add_executable(aether_valign_parse_test tests/test_valign_parse.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_valign_parse_test PRIVATE include src)
    target_compile_definitions(aether_valign_parse_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.valign-parse COMMAND aether_valign_parse_test)
    # TABLES T1a: border-spacing in the separated model + row-group boxes (Chrome numbers, no text).
    add_executable(aether_table_spacing_test tests/test_table_spacing.cpp)
    target_link_libraries(aether_table_spacing_test PRIVATE AetherUI::Core)
    add_test(NAME aether.table-spacing COMMAND aether_table_spacing_test)
    # TABLES T1b: collapsed borders (conflict resolution, half borders, table border); Chrome numbers, text-free cells.
    add_executable(aether_table_collapse_test tests/test_table_collapse.cpp)
    target_link_libraries(aether_table_collapse_test PRIVATE AetherUI::Core)
    add_test(NAME aether.table-collapse COMMAND aether_table_collapse_test)
    # TABLES T2: automatic column algorithm (Blink port), colspan / rowspan, table-layout:fixed, measurement cache. Chrome 159 numbers.
    add_executable(aether_table_columns_test tests/test_table_columns.cpp)
    target_link_libraries(aether_table_columns_test PRIVATE AetherUI::Core)
    add_test(NAME aether.table-columns COMMAND aether_table_columns_test)
    add_executable(aether_table_spans_test tests/test_table_spans.cpp)
    target_link_libraries(aether_table_spans_test PRIVATE AetherUI::Core)
    add_test(NAME aether.table-spans COMMAND aether_table_spans_test)
    # TABLES T3a: table-cell vertical-align (pure helpers + Chrome 159 rects).
    add_executable(aether_table_valign_unit_test tests/test_table_valign_unit.cpp src/layout/table_layout.cpp)
    target_include_directories(aether_table_valign_unit_test PRIVATE src/layout)
    add_test(NAME aether.table-valign-unit COMMAND aether_table_valign_unit_test)
    add_executable(aether_table_valign_test tests/test_table_valign.cpp)
    target_link_libraries(aether_table_valign_test PRIVATE AetherUI::Core)
    add_test(NAME aether.table-valign COMMAND aether_table_valign_test)
    add_executable(aether_button_center_test tests/test_button_center.cpp)
    target_link_libraries(aether_button_center_test PRIVATE AetherUI::Core)
    add_test(NAME aether.button-center COMMAND aether_button_center_test)
    add_executable(aether_table_fixed_test tests/test_table_fixed.cpp)
    target_link_libraries(aether_table_fixed_test PRIVATE AetherUI::Core)
    add_test(NAME aether.table-fixed COMMAND aether_table_fixed_test)
    add_executable(aether_table_measure_cache_test tests/test_table_measure_cache.cpp)
    target_link_libraries(aether_table_measure_cache_test PRIVATE AetherUI::Core)
    add_test(NAME aether.table-measure-cache COMMAND aether_table_measure_cache_test)
    set_tests_properties(aether.table-measure-cache PROPERTIES TIMEOUT 300)
    add_executable(aether_style_semantic_diff_test tests/test_style_semantic_diff.cpp src/css/frozen_c_string.cpp)
    target_link_libraries(aether_style_semantic_diff_test PRIVATE AetherUI::Core)
    add_test(NAME aether.style-semantic-diff COMMAND aether_style_semantic_diff_test)
    add_executable(aether_style_semantic_diff_oom_test tests/test_style_semantic_diff_oom.cpp src/css/frozen_c_string.cpp)
    target_link_libraries(aether_style_semantic_diff_oom_test PRIVATE AetherUI::Core)
    add_test(NAME aether.style-semantic-diff-oom COMMAND aether_style_semantic_diff_oom_test)

    add_executable(aether_table_cell_final_private_test
        tests/test_table_cell_final_private.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_table_cell_final_private_test PRIVATE include src)
    target_compile_definitions(aether_table_cell_final_private_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.table-cell-final-private COMMAND aether_table_cell_final_private_test)

    foreach(flex_text_test lifetime sequences)
        add_executable(aether_flex_text_${flex_text_test}_test
            tests/test_flex_text_${flex_text_test}.cpp
            $<TARGET_OBJECTS:aether_flex_text_test_core>)
        target_include_directories(aether_flex_text_${flex_text_test}_test PRIVATE include src)
        target_compile_definitions(aether_flex_text_${flex_text_test}_test PRIVATE AETHER_EXPORTS)
        add_test(NAME aether.flex-text-${flex_text_test} COMMAND aether_flex_text_${flex_text_test}_test)
    endforeach()

    add_executable(aether_flex_cross_auto_test tests/test_flex_cross_auto.cpp)
    target_link_libraries(aether_flex_cross_auto_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-cross-auto COMMAND aether_flex_cross_auto_test)

    # Use authentic core objects for the full layout/clone allocation sweep.
    add_executable(aether_flex_cross_auto_lifetime_test
        tests/test_flex_cross_auto_lifetime.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_flex_cross_auto_lifetime_test PRIVATE include src)
    target_compile_definitions(aether_flex_cross_auto_lifetime_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.flex-cross-auto-lifetime COMMAND aether_flex_cross_auto_lifetime_test)

    add_executable(aether_flex_content_basis_lifetime_test
        tests/test_flex_content_basis_lifetime.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_flex_content_basis_lifetime_test PRIVATE include src)
    target_compile_definitions(aether_flex_content_basis_lifetime_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.flex-content-basis-lifetime COMMAND aether_flex_content_basis_lifetime_test)

    add_executable(aether_flex_intrinsic_basis_lifetime_test
        tests/test_flex_intrinsic_basis_lifetime.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_flex_intrinsic_basis_lifetime_test PRIVATE include src)
    target_compile_definitions(aether_flex_intrinsic_basis_lifetime_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.flex-intrinsic-basis-lifetime COMMAND aether_flex_intrinsic_basis_lifetime_test)

    add_executable(aether_descendant_intrinsic_width_lifetime_test
        tests/test_descendant_intrinsic_width_lifetime.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_descendant_intrinsic_width_lifetime_test PRIVATE include src)
    target_compile_definitions(aether_descendant_intrinsic_width_lifetime_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.descendant-intrinsic-width-lifetime COMMAND aether_descendant_intrinsic_width_lifetime_test)

    add_executable(aether_cyclic_intrinsic_edges_lifetime_test
        tests/test_cyclic_intrinsic_edges_lifetime.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_cyclic_intrinsic_edges_lifetime_test PRIVATE include src)
    target_compile_definitions(aether_cyclic_intrinsic_edges_lifetime_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.cyclic-intrinsic-edges-lifetime COMMAND aether_cyclic_intrinsic_edges_lifetime_test)

    # The test includes the authentic layout engine to exercise its private
    # final validator. Compile every other core source exactly once, without a DSO.
    get_target_property(intrusive_registry_core_sources aether_core SOURCES)
    list(REMOVE_ITEM intrusive_registry_core_sources src/layout/layout_engine.cpp)
    add_executable(aether_layout_intrusive_registry_test tests/test_layout_intrusive_registry.cpp
        ${intrusive_registry_core_sources})
    target_include_directories(aether_layout_intrusive_registry_test PRIVATE include src src/layout)
    target_compile_definitions(aether_layout_intrusive_registry_test PRIVATE AETHER_EXPORTS)
    if(NOT MSVC)
        target_compile_options(aether_layout_intrusive_registry_test PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME aether.layout-intrusive-registry COMMAND aether_layout_intrusive_registry_test)

    # Standalone resolver tests also compile both authentic scope readers.
    # Satisfy their private implementation dependencies without exporting them.
    get_property(reader_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(reader_target IN LISTS reader_targets)
        get_target_property(reader_sources ${reader_target} SOURCES)
        if("src/style_runtime/variable_resolver.cpp" IN_LIST reader_sources OR
           "src/style_runtime/custom_property_scope.cpp" IN_LIST reader_sources)
            foreach(reader_source src/style_runtime/frozen_runtime_metadata.cpp src/css/frozen_c_string.cpp)
                if(NOT reader_source IN_LIST reader_sources)
                    target_sources(${reader_target} PRIVATE ${reader_source})
                endif()
            endforeach()
        endif()
    endforeach()
endif()

if(AETHERUI_BUILD_TESTS AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Link the real core objects so wrapping reaches every checked-edge call.
    get_target_property(checked_edges_core_sources aether_core SOURCES)
    add_executable(aether_layout_checked_edges_test tests/test_layout_checked_edges.cpp
        ${checked_edges_core_sources})
    target_include_directories(aether_layout_checked_edges_test PRIVATE include src)
    target_compile_definitions(aether_layout_checked_edges_test PRIVATE AETHER_EXPORTS)
    set_target_properties(aether_layout_checked_edges_test PROPERTIES INTERPROCEDURAL_OPTIMIZATION FALSE)
    target_compile_options(aether_layout_checked_edges_test PRIVATE -ffp-contract=off -fno-lto)
    target_link_options(aether_layout_checked_edges_test PRIVATE -fno-lto -Wl,--wrap=aether_css_length_resolve)
    add_test(NAME aether.layout-checked-edges COMMAND aether_layout_checked_edges_test)

    add_executable(aether_layout_checked_edges_atomic_test tests/test_layout_checked_edges_atomic.cpp
        ${checked_edges_core_sources})
    target_include_directories(aether_layout_checked_edges_atomic_test PRIVATE include src)
    target_compile_definitions(aether_layout_checked_edges_atomic_test PRIVATE AETHER_EXPORTS)
    set_target_properties(aether_layout_checked_edges_atomic_test PROPERTIES INTERPROCEDURAL_OPTIMIZATION FALSE)
    target_compile_options(aether_layout_checked_edges_atomic_test PRIVATE -ffp-contract=off -fno-lto)
    target_link_options(aether_layout_checked_edges_atomic_test PRIVATE -fno-lto
        -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc)
    add_test(NAME aether.layout-checked-edges-atomic COMMAND aether_layout_checked_edges_atomic_test)
endif()

if(AETHERUI_BUILD_TESTS AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Interpose real sampler boundaries while preserving the production core target.
    get_target_property(contextual_sampler_core_sources aether_core SOURCES)
    add_executable(aether_contextual_sampler_atomic_test tests/test_contextual_sampler_atomic.cpp
        ${contextual_sampler_core_sources})
    target_include_directories(aether_contextual_sampler_atomic_test PRIVATE include src)
    target_compile_definitions(aether_contextual_sampler_atomic_test PRIVATE AETHER_EXPORTS)
    set_target_properties(aether_contextual_sampler_atomic_test PROPERTIES INTERPROCEDURAL_OPTIMIZATION FALSE)
    target_compile_options(aether_contextual_sampler_atomic_test PRIVATE
        -ffp-contract=off -fno-lto -g -fno-omit-frame-pointer -fno-pie)
    target_link_options(aether_contextual_sampler_atomic_test PRIVATE -fno-lto -no-pie
        -Wl,--wrap=_ZN6aether5style19export_style_handleERKNS0_10MapVersionERKSt10shared_ptrIKNS0_16FrozenNodeRecordEEPP30aether_computed_style_handle_s
        -Wl,--wrap=_Z39accumulate_scrollable_descendant_extentPK19aether_layout_box_sbbRfS2_
        -Wl,--wrap=aether_style_map_get -Wl,--wrap=aether_computed_style_handle_clone
        -Wl,--wrap=aether_computed_style_handle_destroy
        -Wl,--wrap=__cxa_throw
        -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc)
    add_test(NAME aether.contextual-sampler-atomic COMMAND aether_contextual_sampler_atomic_test)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_inline_hanging_oom_test tests/test_inline_hanging_oom.cpp)
    target_link_libraries(aether_inline_hanging_oom_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.inline-hanging-oom COMMAND aether_inline_hanging_oom_test)

    add_executable(aether_inline_hanging_scroll_test tests/test_inline_hanging_scroll.cpp src/layout/layout_scroll.cpp)
    target_include_directories(aether_inline_hanging_scroll_test PRIVATE src)
    target_link_libraries(aether_inline_hanging_scroll_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.inline-hanging-scroll COMMAND aether_inline_hanging_scroll_test)

    add_executable(aether_inline_hanging_paint_test tests/test_inline_hanging_paint.cpp)
    target_link_libraries(aether_inline_hanging_paint_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.inline-hanging-paint COMMAND aether_inline_hanging_paint_test)

    add_executable(aether_inline_hanging_contract_test tests/test_inline_hanging_contract.cpp)
    target_link_libraries(aether_inline_hanging_contract_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.inline-hanging-contract COMMAND aether_inline_hanging_contract_test)

    add_executable(aether_inline_hanging_test tests/test_inline_hanging.cpp)
    target_link_libraries(aether_inline_hanging_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.inline-hanging COMMAND aether_inline_hanging_test)

    add_executable(aether_flex_intrinsic_width_test tests/test_flex_intrinsic_width.cpp)
    target_link_libraries(aether_flex_intrinsic_width_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.flex-intrinsic-width COMMAND aether_flex_intrinsic_width_test)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_block_static_position_test tests/test_block_static_position.cpp)
    target_link_libraries(aether_block_static_position_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.block-static-position COMMAND aether_block_static_position_test)

    add_executable(aether_block_static_position_lifetime_test
        tests/test_block_static_position_lifetime.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_block_static_position_lifetime_test PRIVATE include src)
    target_compile_definitions(aether_block_static_position_lifetime_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.block-static-position-lifetime COMMAND aether_block_static_position_lifetime_test)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_password_presentation_test tests/test_password_presentation.cpp)
    target_link_libraries(aether_password_presentation_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.password-presentation COMMAND aether_password_presentation_test)

    # Authentic shared core objects make process-local allocation injection
    # exercise the implementation without adding an installed ABI seam.
    add_executable(aether_password_presentation_lifetime_test
        tests/test_password_presentation_lifetime.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_password_presentation_lifetime_test PRIVATE include src)
    target_compile_definitions(aether_password_presentation_lifetime_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.password-presentation-lifetime COMMAND aether_password_presentation_lifetime_test)
endif()

if(AETHERUI_BUILD_TESTS AND NOT MSVC)
    # Keep every test translation unit on the same floating-point contract as
    # the core without changing the core's benchmark-comparable compiler flags.
    get_property(fp_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(fp_test_target IN LISTS fp_test_targets)
        if(NOT "${fp_test_target}" STREQUAL "aether_core")
            get_target_property(fp_test_type ${fp_test_target} TYPE)
            if(fp_test_type STREQUAL "EXECUTABLE" OR fp_test_type STREQUAL "OBJECT_LIBRARY")
                get_target_property(fp_test_options ${fp_test_target} COMPILE_OPTIONS)
                if(NOT "-ffp-contract=off" IN_LIST fp_test_options)
                    target_compile_options(${fp_test_target} PRIVATE -ffp-contract=off)
                endif()
            endif()
        endif()
    endforeach()
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_inline_capitalization_test tests/test_inline_capitalization.cpp)
    target_link_libraries(aether_inline_capitalization_test PRIVATE AetherUI::Core)
    add_test(NAME aether.inline-capitalization COMMAND aether_inline_capitalization_test)
    foreach(text_locale C en_US tr_TR)
        add_test(NAME aether.text-locale-${text_locale}
            COMMAND aether_inline_capitalization_test --text-locale ${text_locale})
        set_tests_properties(aether.text-locale-${text_locale} PROPERTIES RUN_SERIAL TRUE)
    endforeach()
    set_tests_properties(aether.text-locale-en_US aether.text-locale-tr_TR
        PROPERTIES SKIP_RETURN_CODE 77)

endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_inline_capitalization_intrinsic_test
        tests/test_inline_capitalization_intrinsic.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_inline_capitalization_intrinsic_test PRIVATE include src)
    target_compile_definitions(aether_inline_capitalization_intrinsic_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.inline-capitalization-intrinsic COMMAND aether_inline_capitalization_intrinsic_test)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_flex_static_position_lifetime_test
        tests/test_flex_static_position_lifetime.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_flex_static_position_lifetime_test PRIVATE include src)
    target_compile_definitions(aether_flex_static_position_lifetime_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.flex-static-position-lifetime COMMAND aether_flex_static_position_lifetime_test)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_flex_static_position_test tests/test_flex_static_position.cpp)
    target_link_libraries(aether_flex_static_position_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-static-position COMMAND aether_flex_static_position_test)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_flex_static_position_contextual_test tests/test_flex_static_position_contextual.cpp)
    target_link_libraries(aether_flex_static_position_contextual_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-static-position-contextual COMMAND aether_flex_static_position_contextual_test)
endif()

if(AETHERUI_BUILD_TESTS)
    foreach(kind pipeline geometry context)
        add_executable(aether_corner_radius_${kind}_test tests/test_corner_radius_${kind}.cpp)
        target_link_libraries(aether_corner_radius_${kind}_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
        add_test(NAME aether.corner-radius-${kind} COMMAND aether_corner_radius_${kind}_test)
    endforeach()
endif()

if(AETHERUI_BUILD_TESTS AND NOT MSVC)
    # These selected regressions are registered below the common FP policy loop.
    foreach(target aether_inline_capitalization_test aether_flex_static_position_test
            aether_flex_static_position_contextual_test aether_flex_static_position_lifetime_test)
        target_compile_options(${target} PRIVATE -ffp-contract=off)
    endforeach()
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_inline_units_test tests/test_inline_units.cpp)
    target_link_libraries(aether_inline_units_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.inline-units COMMAND aether_inline_units_test)
endif()
if(AETHERUI_BUILD_TESTS)
    add_executable(aether_inline_units_intrinsic_test tests/test_inline_units_intrinsic.cpp $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_inline_units_intrinsic_test PRIVATE include src)
    target_compile_definitions(aether_inline_units_intrinsic_test PRIVATE AETHER_EXPORTS)
    target_link_libraries(aether_inline_units_intrinsic_test PRIVATE ${CMAKE_DL_LIBS})
    add_test(NAME aether.inline-units-intrinsic COMMAND aether_inline_units_intrinsic_test)
endif()
if(AETHERUI_BUILD_TESTS)
    add_executable(aether_inline_units_oom_test tests/test_inline_units_oom.cpp)
    target_link_libraries(aether_inline_units_oom_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.inline-units-oom COMMAND aether_inline_units_oom_test)
endif()
if(AETHERUI_BUILD_TESTS AND NOT MSVC)
    foreach(target aether_inline_units_test aether_inline_units_intrinsic_test aether_inline_units_oom_test)
        target_compile_options(${target} PRIVATE -ffp-contract=off)
    endforeach()
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_html_data_newlines_test tests/test_html_data_newlines.cpp)
    target_link_libraries(aether_html_data_newlines_test PRIVATE AetherUI::Core ${CMAKE_DL_LIBS})
    add_test(NAME aether.html-data-newlines COMMAND aether_html_data_newlines_test)
    if(NOT MSVC)
        target_compile_options(aether_html_data_newlines_test PRIVATE -ffp-contract=off)
    endif()
endif()

if(AETHERUI_BUILD_TESTS AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(aether_html_data_newlines_oom_test tests/test_html_data_newlines_oom.cpp)
    target_link_libraries(aether_html_data_newlines_oom_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-data-newlines-oom COMMAND aether_html_data_newlines_oom_test)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_html_source_newlines_test tests/test_html_source_newlines.cpp)
    target_link_libraries(aether_html_source_newlines_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-source-newlines COMMAND aether_html_source_newlines_test)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_html_pre_leading_lf_test tests/test_html_pre_leading_lf.cpp)
    target_link_libraries(aether_html_pre_leading_lf_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-pre-leading-lf COMMAND aether_html_pre_leading_lf_test)

    add_executable(aether_html_pre_leading_lf_consumers_test tests/test_html_pre_leading_lf_consumers.cpp)
    target_link_libraries(aether_html_pre_leading_lf_consumers_test PRIVATE AetherUI::Core)
    add_test(NAME aether.html-pre-leading-lf-consumers COMMAND aether_html_pre_leading_lf_consumers_test)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_flex_inflexible_intrinsic_test tests/test_flex_inflexible_intrinsic.cpp)
    target_link_libraries(aether_flex_inflexible_intrinsic_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-inflexible-intrinsic COMMAND aether_flex_inflexible_intrinsic_test)

    add_executable(aether_flex_inflexible_intrinsic_pure_test
        tests/test_flex_inflexible_intrinsic_pure.cpp
        src/layout/flex_resolver.cpp src/layout/intrinsic_sizing.cpp)
    target_include_directories(aether_flex_inflexible_intrinsic_pure_test PRIVATE include src/layout)
    add_test(NAME aether.flex-inflexible-intrinsic-pure COMMAND aether_flex_inflexible_intrinsic_pure_test)

    add_executable(aether_flex_inflexible_intrinsic_lifetime_test
        tests/test_flex_inflexible_intrinsic_lifetime.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_flex_inflexible_intrinsic_lifetime_test PRIVATE include src)
    target_compile_definitions(aether_flex_inflexible_intrinsic_lifetime_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.flex-inflexible-intrinsic-lifetime COMMAND aether_flex_inflexible_intrinsic_lifetime_test)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_flex_wrap_intrinsic_test tests/test_flex_wrap_intrinsic.cpp)
    target_link_libraries(aether_flex_wrap_intrinsic_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-wrap-intrinsic COMMAND aether_flex_wrap_intrinsic_test)

    add_executable(aether_flex_wrap_intrinsic_pure_test
        tests/test_flex_wrap_intrinsic_pure.cpp src/layout/intrinsic_sizing.cpp)
    target_include_directories(aether_flex_wrap_intrinsic_pure_test PRIVATE src/layout)
    add_test(NAME aether.flex-wrap-intrinsic-pure COMMAND aether_flex_wrap_intrinsic_pure_test)

    foreach(kind lifetime measurement)
        add_executable(aether_flex_wrap_intrinsic_${kind}_test
            tests/test_flex_wrap_intrinsic_${kind}.cpp
            $<TARGET_OBJECTS:aether_flex_text_test_core>)
        target_include_directories(aether_flex_wrap_intrinsic_${kind}_test PRIVATE include src)
        target_compile_definitions(aether_flex_wrap_intrinsic_${kind}_test PRIVATE AETHER_EXPORTS)
        add_test(NAME aether.flex-wrap-intrinsic-${kind} COMMAND aether_flex_wrap_intrinsic_${kind}_test)
    endforeach()
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_flex_definite_basis_test tests/test_flex_definite_basis.cpp)
    target_link_libraries(aether_flex_definite_basis_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-definite-basis COMMAND aether_flex_definite_basis_test)

    foreach(kind lifetime measurement)
        add_executable(aether_flex_definite_basis_${kind}_test
            tests/test_flex_definite_basis_${kind}.cpp
            $<TARGET_OBJECTS:aether_flex_text_test_core>)
        target_include_directories(aether_flex_definite_basis_${kind}_test PRIVATE include src)
        target_compile_definitions(aether_flex_definite_basis_${kind}_test PRIVATE AETHER_EXPORTS)
        add_test(NAME aether.flex-definite-basis-${kind} COMMAND aether_flex_definite_basis_${kind}_test)
    endforeach()
    # Keep the full depth/callback matrix bounded while allowing instrumented
    # runs on slower hosts (ASan/UBSan with LSan takes about 150 s on a 4-core VPS).
    set_tests_properties(aether.flex-definite-basis-measurement PROPERTIES TIMEOUT 600)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_flex_stretch_deferred_test tests/test_flex_stretch_deferred.cpp)
    target_link_libraries(aether_flex_stretch_deferred_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-stretch-deferred COMMAND aether_flex_stretch_deferred_test)

    add_executable(aether_flex_column_stretch_test tests/test_flex_column_stretch.cpp)
    target_link_libraries(aether_flex_column_stretch_test PRIVATE AetherUI::Core)
    if(NOT MSVC)
        target_compile_options(aether_flex_column_stretch_test PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME aether.flex-column-stretch COMMAND aether_flex_column_stretch_test)

    add_executable(aether_flex_stretch_deferred_private_test
        tests/test_flex_stretch_deferred_private.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_flex_stretch_deferred_private_test PRIVATE include src)
    target_compile_definitions(aether_flex_stretch_deferred_private_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.flex-stretch-deferred-private COMMAND aether_flex_stretch_deferred_private_test)
    set_tests_properties(aether.flex-stretch-deferred aether.flex-stretch-deferred-private aether.flex-column-stretch
        PROPERTIES TIMEOUT 120)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_lay01_robust_test tests/test_lay01_robust.cpp)
    target_link_libraries(aether_lay01_robust_test PRIVATE AetherUI::Core)
    add_test(NAME aether.lay01-robust COMMAND aether_lay01_robust_test)
    set_tests_properties(aether.lay01-robust PROPERTIES TIMEOUT 120)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_flex_column_basis_test tests/test_flex_column_basis.cpp)
    target_link_libraries(aether_flex_column_basis_test PRIVATE AetherUI::Core)
    add_test(NAME aether.flex-column-basis COMMAND aether_flex_column_basis_test)

    add_executable(aether_flex_column_basis_private_test
        tests/test_flex_column_basis_private.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_flex_column_basis_private_test PRIVATE include src)
    target_compile_definitions(aether_flex_column_basis_private_test PRIVATE AETHER_EXPORTS)
    add_test(NAME aether.flex-column-basis-private COMMAND aether_flex_column_basis_private_test)
    if(NOT MSVC)
        target_compile_options(aether_flex_column_basis_test PRIVATE -ffp-contract=off)
        target_compile_options(aether_flex_column_basis_private_test PRIVATE -ffp-contract=off)
    endif()
    set_tests_properties(aether.flex-column-basis aether.flex-column-basis-private
        PROPERTIES TIMEOUT 120)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_flex_reverse_test tests/test_flex_reverse.cpp)
    target_link_libraries(aether_flex_reverse_test PRIVATE AetherUI::Core)
    if(NOT MSVC)
        target_compile_options(aether_flex_reverse_test PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME aether.flex-reverse COMMAND aether_flex_reverse_test)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_flex_reverse_private_test
        tests/test_flex_reverse_private.cpp
        $<TARGET_OBJECTS:aether_flex_text_test_core>)
    target_include_directories(aether_flex_reverse_private_test PRIVATE include src)
    target_compile_definitions(aether_flex_reverse_private_test PRIVATE AETHER_EXPORTS)
    if(NOT MSVC)
        target_compile_options(aether_flex_reverse_private_test PRIVATE -ffp-contract=off)
    endif()
    add_test(NAME aether.flex-reverse-private COMMAND aether_flex_reverse_private_test)
    set_tests_properties(aether.flex-reverse-private PROPERTIES TIMEOUT 120)
endif()

# Existing white-box targets reuse the exact core source list, now including
# private preparation units. Keep that include path private in those targets too.
foreach(surface_core_test IN ITEMS aether_stylesheet_source_order_runtime_test
        aether_rule_index_test_core aether_contextual_geometry_malloc_test
        aether_layout_immutable_consumers_test aether_flex_text_test_core
        aether_layout_intrusive_registry_test aether_layout_checked_edges_test aether_layout_checked_edges_atomic_test
        aether_contextual_sampler_atomic_test)
    if(TARGET ${surface_core_test})
        target_include_directories(${surface_core_test} PRIVATE src/rendering/preparation/include)
        target_link_libraries(${surface_core_test} PRIVATE Threads::Threads)
    endif()
endforeach()
if(AETHERUI_BUILD_TESTS)
    add_executable(aether_native_surface_test tests/test_native_surface.c)
    set_target_properties(aether_native_surface_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_native_surface_test PRIVATE AetherUI::Core Threads::Threads)
    if(NOT MSVC)
        target_compile_options(aether_native_surface_test PRIVATE -Werror)
    endif()
    add_test(NAME aether.native-surface COMMAND aether_native_surface_test)
    # Render propio, ruta general con texto: host de texto propio +
    # aether_surface_render_with_text sobre la lista publica del motor.
    add_executable(aether_native_surface_general_text_test tests/test_native_surface_general_text.c)
    set_target_properties(aether_native_surface_general_text_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_native_surface_general_text_test PRIVATE AetherUI::Core Threads::Threads)
    if(NOT MSVC)
        target_compile_options(aether_native_surface_general_text_test PRIVATE -Werror)
    endif()
    add_test(NAME aether.native-surface-general-text COMMAND aether_native_surface_general_text_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
    # Render propio (T4.6): almacen de imagenes publico y
    # aether_surface_render_with_images sobre la lista general.
    add_executable(aether_native_surface_image_store_test tests/test_native_surface_image_store.c)
    set_target_properties(aether_native_surface_image_store_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_native_surface_image_store_test PRIVATE AetherUI::Core Threads::Threads)
    if(NOT MSVC)
        target_compile_options(aether_native_surface_image_store_test PRIVATE -Werror)
    endif()
    add_test(NAME aether.native-surface-image-store COMMAND aether_native_surface_image_store_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf")
    # Render propio (T1.4): la misma lista sin texto por las dos capturas,
    # aether_surface_render y aether_surface_render_with_text.
    add_executable(aether_native_surface_route_parity_test tests/test_native_surface_route_parity.c)
    set_target_properties(aether_native_surface_route_parity_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_native_surface_route_parity_test PRIVATE AetherUI::Core Threads::Threads)
    if(NOT MSVC)
        target_compile_options(aether_native_surface_route_parity_test PRIVATE -Werror)
    endif()
    add_test(NAME aether.native-surface-route-parity COMMAND aether_native_surface_route_parity_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
    # Render propio: el cuadro no depende de los pixeles que la superficie tenia
    # antes (el nucleo no borra lo que un relleno opaco va a escribir entero).
    add_executable(aether_native_surface_clear_skip_test tests/test_native_surface_clear_skip.c)
    set_target_properties(aether_native_surface_clear_skip_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_native_surface_clear_skip_test PRIVATE AetherUI::Core Threads::Threads)
    if(NOT MSVC)
        target_compile_options(aether_native_surface_clear_skip_test PRIVATE -Werror)
    endif()
    add_test(NAME aether.native-surface-clear-skip COMMAND aether_native_surface_clear_skip_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
    # Render propio: la cache de integrales de borde de sombras entre cuadros da
    # en la misma superficie los mismos bytes que una superficie nueva y que el
    # oraculo (roadmap T4.3, coste).
    add_executable(aether_native_surface_shadow_cache_test tests/test_native_surface_shadow_cache.c)
    set_target_properties(aether_native_surface_shadow_cache_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_native_surface_shadow_cache_test PRIVATE AetherUI::Core Threads::Threads)
    if(NOT MSVC)
        target_compile_options(aether_native_surface_shadow_cache_test PRIVATE -Werror)
    endif()
    add_test(NAME aether.native-surface-shadow-cache COMMAND aether_native_surface_shadow_cache_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
    add_executable(aether_shadow_axis_cache_test tests/test_shadow_axis_cache.cpp)
    target_include_directories(aether_shadow_axis_cache_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(aether_shadow_axis_cache_test PRIVATE -Wall -Wextra -pedantic -UNDEBUG)
    endif()
    add_test(NAME aether.shadow-axis-cache COMMAND aether_shadow_axis_cache_test)
    # Sombra de caja con radios (T4.2): cobro igual a lo evaluado, cache de filas
    # sin efecto en los bits y error frente a una verdad independiente.
    add_executable(aether_rounded_shadow_test tests/test_rounded_shadow.cpp)
    target_include_directories(aether_rounded_shadow_test PRIVATE src)
    target_compile_features(aether_rounded_shadow_test PRIVATE cxx_std_20)
    if(NOT MSVC)
        target_compile_options(aether_rounded_shadow_test PRIVATE -Wall -Wextra -pedantic -UNDEBUG)
    endif()
    add_test(NAME aether.rounded-shadow COMMAND aether_rounded_shadow_test)
    # Sombra con desenfoque menor que 1 px (T4.2): integral por eje en forma
    # cerrada, renderizador y tablas con radios frente a una verdad aparte.
    add_executable(aether_shadow_small_blur_test tests/test_shadow_small_blur.cpp
        src/rendering/software/software_renderer.cpp
        src/rendering/native_frame.cpp
        src/rendering/preparation/aether_command_source.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_shadow_small_blur_test PRIVATE src
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_shadow_small_blur_test PRIVATE cxx_std_20)
    set_target_properties(aether_shadow_small_blur_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.shadow-small-blur COMMAND aether_shadow_small_blur_test)
    # Render propio: el rasterizado por tramos tiene que dar los mismos bytes que
    # el oraculo pixel a pixel (roadmap T0.6). La variante larga solo corre con
    # `ctest -C Nightly`.
    add_executable(aether_native_surface_span_equivalence_test tests/test_native_surface_span_equivalence.c)
    set_target_properties(aether_native_surface_span_equivalence_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_compile_definitions(aether_native_surface_span_equivalence_test PRIVATE EXPECTED_STRICT_SCENES=48)
    target_link_libraries(aether_native_surface_span_equivalence_test PRIVATE AetherUI::Core Threads::Threads)
    if(NOT MSVC)
        target_compile_options(aether_native_surface_span_equivalence_test PRIVATE -Werror)
    endif()
    add_test(NAME aether.native-surface-span-equivalence COMMAND aether_native_surface_span_equivalence_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
    add_test(NAME aether.native-surface-span-equivalence-long CONFIGURATIONS Nightly COMMAND aether_native_surface_span_equivalence_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf" 2000 0x5eed1234)
    # Benchmark del render propio por la ABI publica (roadmap T0.7). La prueba
    # registrada es una pasada corta para que el benchmark no se rompa; las
    # medidas se toman a mano con una build Release (ver native/bench/README.md).
    add_executable(aether_native_surface_render_benchmark tests/benchmark_native_surface_render.c)
    set_target_properties(aether_native_surface_render_benchmark PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_native_surface_render_benchmark PRIVATE AetherUI::Core Threads::Threads)
    add_test(NAME aether.native-surface-render-benchmark-smoke COMMAND aether_native_surface_render_benchmark
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf" --frames 2 --size 720p)
    # Imagenes de referencia del render propio (roadmap T0.9): hashes en las
    # cuatro escalas e imagenes sin comprimir a escala 1 en tests/golden/.
    # Para regenerarlas tras revisar el cambio: ejecutar el binario con --update.
    add_executable(aether_native_surface_golden_test tests/test_native_surface_golden.c)
    set_target_properties(aether_native_surface_golden_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_native_surface_golden_test PRIVATE AetherUI::Core Threads::Threads)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/native-surface-golden")
    add_test(NAME aether.native-surface-golden COMMAND aether_native_surface_golden_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden" "${CMAKE_CURRENT_BINARY_DIR}/native-surface-golden")
    add_executable(aether_golden_diff tests/aether_golden_diff.c)
    set_target_properties(aether_golden_diff PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    # Almacen de cuadros (native_frame): transacciones, hilo propietario y,
    # desde T2.1, reutilizacion de los pixeles de un cuadro reemplazado.
    add_executable(aether_native_frame_test tests/test_native_frame.cpp src/rendering/native_frame.cpp)
    target_include_directories(aether_native_frame_test PRIVATE src)
    # La prueba usa assert() y exige NDEBUG sin definir (#error), tambien en
    # MSVC: -UNDEBUG va fuera de la guarda (cl lo acepta como /U).
    if(NOT MSVC)
        target_compile_options(aether_native_frame_test PRIVATE -Wall -Wextra -pedantic)
    endif()
    target_compile_options(aether_native_frame_test PRIVATE -UNDEBUG)
    find_package(Threads REQUIRED)
    target_link_libraries(aether_native_frame_test PRIVATE Threads::Threads)
    add_test(NAME aether.native-frame COMMAND aether_native_frame_test)

    # T1.1: cuadro resuelto (representacion intermedia comun a los backends).
    # Solo cabeceras: no enlaza el nucleo ni ningun backend.
    add_executable(aether_resolved_frame_test tests/test_resolved_frame.cpp)
    target_include_directories(aether_resolved_frame_test PRIVATE src)
    if(NOT MSVC)
        target_compile_options(aether_resolved_frame_test PRIVATE -Wall -Wextra -pedantic -Werror)
    endif()
    add_test(NAME aether.resolved-frame COMMAND aether_resolved_frame_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/resolved-frame-v1.txt")

    # T1.2, paso 1: resolvedor. Prepara un cuadro a mano y lo resuelve; no
    # enlaza el rasterizador.
    add_executable(aether_resolve_test tests/test_resolve.cpp
        src/rendering/preparation/paint_snapshot.cpp
        src/rendering/preparation/preparation_metrics.cpp)
    target_include_directories(aether_resolve_test PRIVATE src
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/preparation/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(aether_resolve_test PRIVATE cxx_std_20)
    set_target_properties(aether_resolve_test PROPERTIES CXX_EXTENSIONS OFF)
    add_test(NAME aether.resolve COMMAND aether_resolve_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/resolve-v1.txt")
endif()
# $<TARGET_OBJECTS:...> does not propagate object-library link requirements.
get_property(surface_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(surface_test_target IN LISTS surface_test_targets)
    get_target_property(surface_test_sources ${surface_test_target} SOURCES)
    if("${surface_test_sources}" MATCHES "TARGET_OBJECTS:aether_(rule_index|flex_text)_test_core")
        target_link_libraries(${surface_test_target} PRIVATE Threads::Threads)
    endif()
endforeach()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_native_html_ltr_test tests/test_native_html_ltr.c)
    set_target_properties(aether_native_html_ltr_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_native_html_ltr_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_html_ltr_test PRIVATE -Werror)
    add_test(NAME aether.native-html-ltr COMMAND aether_native_html_ltr_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/native-html-ltr")
endif()

if(AETHERUI_BUILD_TESTS)
    # Ciclo 03 (o2 del ciclo 02): test_native_html_static_controls.c existía
    # pero no estaba registrado en ningún CMakeLists; se registra aquí.
    add_executable(aether_native_html_static_controls_test tests/test_native_html_static_controls.c)
    set_target_properties(aether_native_html_static_controls_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_native_html_static_controls_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_html_static_controls_test PRIVATE -Werror)
    add_test(NAME aether.native-html-ltr-static-controls COMMAND aether_native_html_static_controls_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/native-html-ltr-static-controls")
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_native_surface_background_image_test tests/test_native_surface_background_image.c)
    set_target_properties(aether_native_surface_background_image_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_include_directories(aether_native_surface_background_image_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(aether_native_surface_background_image_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_surface_background_image_test PRIVATE -Werror)
    add_test(NAME aether.native-surface-background-image COMMAND aether_native_surface_background_image_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/native-surface-background-image")
endif()

if(AETHERUI_BUILD_TESTS)
    # Ciclo 03 (§3.3): gradientes por la API pública de superficie (G1–G8 + G-B0).
    add_executable(aether_native_surface_gradient_test tests/test_native_surface_gradient.c)
    set_target_properties(aether_native_surface_gradient_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_include_directories(aether_native_surface_gradient_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(aether_native_surface_gradient_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_surface_gradient_test PRIVATE -Werror)
    add_test(NAME aether.native-surface-gradient COMMAND aether_native_surface_gradient_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/native-surface-gradient")
endif()

if(AETHERUI_BUILD_TESTS)
    # Ciclo 04 (§3.6): box-shadow por la API pública de superficie (G1–G8 + G-B0).
    add_executable(aether_native_surface_box_shadow_test tests/test_native_surface_box_shadow.c)
    set_target_properties(aether_native_surface_box_shadow_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_include_directories(aether_native_surface_box_shadow_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(aether_native_surface_box_shadow_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_surface_box_shadow_test PRIVATE -Werror)
    add_test(NAME aether.native-surface-box-shadow COMMAND aether_native_surface_box_shadow_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/native-surface-box-shadow")
endif()

if(AETHERUI_BUILD_TESTS)
    # Ciclo 05 (§3.5): translate por la API pública de superficie (G1–G8 + G-B0).
    add_executable(aether_native_surface_translate_test tests/test_native_surface_translate.c)
    set_target_properties(aether_native_surface_translate_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_include_directories(aether_native_surface_translate_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(aether_native_surface_translate_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_surface_translate_test PRIVATE -Werror)
    add_test(NAME aether.native-surface-translate COMMAND aether_native_surface_translate_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/native-surface-translate")
endif()

if(AETHERUI_BUILD_TESTS)
    # Ciclo 13 (§3.1): text-shadow (blur == 0) por la API pública de
    # superficie (S-TS1–S-TS26, +39 checks).
    add_executable(aether_native_surface_text_shadow_test tests/test_native_surface_text_shadow.c)
    set_target_properties(aether_native_surface_text_shadow_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_include_directories(aether_native_surface_text_shadow_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(aether_native_surface_text_shadow_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_surface_text_shadow_test PRIVATE -Werror)
    add_test(NAME aether.native-surface-text-shadow COMMAND aether_native_surface_text_shadow_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/native-surface-text-shadow")
    # Ciclo 14: scroll horizontal, offset 0, en superficie. Copia verbatim
    # del bloque native-surface-text-shadow (ciclo 13).
    add_executable(aether_native_surface_scroll_test tests/test_native_surface_scroll.c)
    set_target_properties(aether_native_surface_scroll_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_include_directories(aether_native_surface_scroll_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(aether_native_surface_scroll_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_surface_scroll_test PRIVATE -Werror)
    add_test(NAME aether.native-surface-scroll COMMAND aether_native_surface_scroll_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/native-surface-scroll")
    # Ciclo 15: scroll vertical, offset 0, + `height` px, en superficie.
    # Espejo del bloque native-surface-scroll (ciclo 14).
    add_executable(aether_native_surface_scroll_vertical_test tests/test_native_surface_scroll_vertical.c)
    set_target_properties(aether_native_surface_scroll_vertical_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_include_directories(aether_native_surface_scroll_vertical_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(aether_native_surface_scroll_vertical_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_surface_scroll_vertical_test PRIVATE -Werror)
    add_test(NAME aether.native-surface-scroll-vertical COMMAND aether_native_surface_scroll_vertical_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/test-native-surface-scroll-vertical")
    # Ciclo 18 (§2): scroll con offset > 0 por la API publica de superficie.
    # Espejo del bloque native-surface-scroll (ciclo 14).
    add_executable(aether_native_surface_scroll_offset_test tests/test_native_surface_scroll_offset.c)
    set_target_properties(aether_native_surface_scroll_offset_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_include_directories(aether_native_surface_scroll_offset_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(aether_native_surface_scroll_offset_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_surface_scroll_offset_test PRIVATE -Werror)
    add_test(NAME aether.native-surface-scroll-offset COMMAND aether_native_surface_scroll_offset_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/test-native-surface-scroll-offset")
    # Ciclo 16 (§3.1): escala entera 2 por la API pública de superficie.
    add_executable(aether_native_surface_scale_test tests/test_native_surface_scale.c)
    set_target_properties(aether_native_surface_scale_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_include_directories(aether_native_surface_scale_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(aether_native_surface_scale_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_surface_scale_test PRIVATE -Werror)
    add_test(NAME aether.native-surface-scale COMMAND aether_native_surface_scale_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/native-surface-scale")
    # Ciclo 17 (§3.1): escalas fraccionarias 1.25/1.5 por la API publica de superficie.
    add_executable(aether_native_surface_scale_frac_test tests/test_native_surface_scale_frac.c)
    set_target_properties(aether_native_surface_scale_frac_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_include_directories(aether_native_surface_scale_frac_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(aether_native_surface_scale_frac_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_surface_scale_frac_test PRIVATE -Werror)
    add_test(NAME aether.native-surface-scale-frac COMMAND aether_native_surface_scale_frac_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/native-surface-scale-frac")
endif()

if(AETHERUI_BUILD_TESTS)
    # Ciclo 07 (§3.5): opacity por la API pública de superficie (O1–O8b, G7, G8, G-B0).
    add_executable(aether_native_surface_opacity_test tests/test_native_surface_opacity.c)
    set_target_properties(aether_native_surface_opacity_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_include_directories(aether_native_surface_opacity_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(aether_native_surface_opacity_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_surface_opacity_test PRIVATE -Werror)
    add_test(NAME aether.native-surface-opacity COMMAND aether_native_surface_opacity_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/native-surface-opacity")
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_example_render_page ${CMAKE_CURRENT_SOURCE_DIR}/../examples/cpp/render-page/main.c)
    set_target_properties(aether_example_render_page PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_example_render_page PRIVATE AetherUI::Core)
    target_compile_options(aether_example_render_page PRIVATE -Werror)
    add_test(NAME aether.example-render-page COMMAND aether_example_render_page
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/example-render-page")
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_native_interaction_test tests/test_native_interaction.c)
    set_target_properties(aether_native_interaction_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_native_interaction_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_interaction_test PRIVATE -Wall -Wextra -Werror -pedantic)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/native-interaction")
    add_test(NAME aether.native-interaction COMMAND aether_native_interaction_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/native-interaction")
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_native_interaction_geometry_test tests/test_native_interaction_geometry.c)
    set_target_properties(aether_native_interaction_geometry_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_native_interaction_geometry_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_native_interaction_geometry_test PRIVATE -Wall -Wextra -Werror -pedantic)
    add_test(NAME aether.native-interaction-geometry COMMAND aether_native_interaction_geometry_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
endif()

if(AETHERUI_BUILD_TESTS)
    add_test(NAME aether.native-interaction-fractional COMMAND aether_native_interaction_geometry_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        --fractional)
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_b0_source_test tests/test_b0_source.c)
    set_target_properties(aether_b0_source_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_link_libraries(aether_b0_source_test PRIVATE AetherUI::Core Threads::Threads)
    # -UNDEBUG: la prueba comprueba con assert() y debe hacerlo tambien en Release.
    target_compile_options(aether_b0_source_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
    add_test(NAME aether.b0-source COMMAND aether_b0_source_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/b0/b0_source_stylesheet_controls.html"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_BINARY_DIR}/b0-source.bgra")
endif()

if(AETHERUI_BUILD_TESTS)
    # Ciclo 01 (§3.5): ABI v2 con imágenes. Incluye background_image_fixtures.h
    # (mismo directorio); estilo require() sin assert() para que -DNDEBUG no
    # vacíe las comprobaciones (ver test_b0_source_v2.c).
    add_executable(aether_b0_source_v2_test tests/test_b0_source_v2.c)
    set_target_properties(aether_b0_source_v2_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_include_directories(aether_b0_source_v2_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(aether_b0_source_v2_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_b0_source_v2_test PRIVATE -Wall -Wextra -Werror -pedantic)
    add_test(NAME aether.b0-source-v2 COMMAND aether_b0_source_v2_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_b0_dom_stylesheet_test tests/test_b0_dom_stylesheet.cpp
        $<TARGET_OBJECTS:aether_rule_index_test_core>)
    target_include_directories(aether_b0_dom_stylesheet_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b0_dom_stylesheet_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_b0_dom_stylesheet_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off)
    target_link_libraries(aether_b0_dom_stylesheet_test PRIVATE Threads::Threads)
    add_test(NAME aether.b0-dom-stylesheet COMMAND aether_b0_dom_stylesheet_test)
    add_executable(aether_b0_source_oom_test tests/test_b0_source_oom.cpp)
    target_link_libraries(aether_b0_source_oom_test PRIVATE AetherUI::Core Threads::Threads)
    add_test(NAME aether.b0-source-oom COMMAND aether_b0_source_oom_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/b0/b0_source_stylesheet_controls.html"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_b1_semantic_page_test tests/test_b1_semantic_page.cpp)
    target_link_libraries(aether_b1_semantic_page_test PRIVATE AetherUI::Core Threads::Threads)
    target_compile_options(aether_b1_semantic_page_test PRIVATE -Wall -Wextra -Werror -pedantic)
    add_test(NAME aether.b1-semantic-page COMMAND aether_b1_semantic_page_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
    add_test(NAME aether.b1-source-oom COMMAND aether_b0_source_oom_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/b0/b1_semantic_page.html"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
endif()

if(AETHERUI_BUILD_TESTS)
    foreach(test b2_inline_wrap b2_inline_failures)
        add_executable(aether_${test}_test tests/test_${test}.cpp)
        target_link_libraries(aether_${test}_test PRIVATE AetherUI::Core Threads::Threads)
        target_compile_options(aether_${test}_test PRIVATE -Wall -Wextra -Werror -pedantic)
        add_test(NAME aether.${test} COMMAND aether_${test}_test
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
    endforeach()
    add_executable(aether_b2_ledger_test tests/test_b2_inline_ledger.cpp)
    target_compile_features(aether_b2_ledger_test PRIVATE cxx_std_20)
    add_test(NAME aether.b2-ledger COMMAND aether_b2_ledger_test)
    add_executable(aether_b2_repertoire_test tests/test_b2_repertoire.cpp src/layout/inline_text.cpp)
    target_include_directories(aether_b2_repertoire_test PRIVATE include src/layout)
    add_test(NAME aether.b2-repertoire COMMAND aether_b2_repertoire_test)
    add_executable(aether_b2_parsed_dom_test tests/test_b2_parsed_dom.cpp)
    target_link_libraries(aether_b2_parsed_dom_test PRIVATE AetherUI::Core)
    add_test(NAME aether.b2-parsed-dom COMMAND aether_b2_parsed_dom_test)
endif()

if(AETHERUI_BUILD_TESTS)
    # Private corruption build: never add these hooks to aether_core or its ABI.
    get_target_property(b2_semantics_sources aether_core SOURCES)
    add_library(aether_b2_semantics_core OBJECT ${b2_semantics_sources})
    target_include_directories(aether_b2_semantics_core PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b2_semantics_core PRIVATE AETHER_EXPORTS AETHER_HTML_LTR_TESTING)
    target_compile_options(aether_b2_semantics_core PRIVATE -UNDEBUG -ffp-contract=off)
    add_executable(aether_b2_semantics_test tests/test_b2_inline_semantics.cpp $<TARGET_OBJECTS:aether_b2_semantics_core>)
    target_include_directories(aether_b2_semantics_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b2_semantics_test PRIVATE AETHER_EXPORTS AETHER_HTML_LTR_TESTING)
    target_link_libraries(aether_b2_semantics_test PRIVATE Threads::Threads)
    add_test(NAME aether.b2-semantics COMMAND aether_b2_semantics_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
    add_executable(aether_b2_margin_geometry_test tests/test_b2_margin_geometry.cpp $<TARGET_OBJECTS:aether_b2_semantics_core>)
    target_include_directories(aether_b2_margin_geometry_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b2_margin_geometry_test PRIVATE AETHER_EXPORTS AETHER_HTML_LTR_TESTING)
    target_compile_options(aether_b2_margin_geometry_test PRIVATE -UNDEBUG -ffp-contract=off)
    target_link_libraries(aether_b2_margin_geometry_test PRIVATE Threads::Threads)
    add_test(NAME aether.b2-margin-geometry COMMAND aether_b2_margin_geometry_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/b0/source_margin_boxes.html")
    add_executable(aether_b2_margin_failures_test tests/test_b2_margin_failures.cpp $<TARGET_OBJECTS:aether_b2_semantics_core>)
    target_include_directories(aether_b2_margin_failures_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_b2_margin_failures_test PRIVATE AETHER_EXPORTS AETHER_HTML_LTR_TESTING)
    target_compile_options(aether_b2_margin_failures_test PRIVATE -UNDEBUG -ffp-contract=off)
    target_link_libraries(aether_b2_margin_failures_test PRIVATE Threads::Threads)
    add_test(NAME aether.b2-margin-failures COMMAND aether_b2_margin_failures_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
    add_test(NAME aether.b2-margin-oom COMMAND aether_b0_source_oom_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/b0/b2_margin_oom.html"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
    add_test(NAME aether.b2-source-oom COMMAND aether_b0_source_oom_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/b0/b2_inline_oom.html"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_source_rounded_boxes_test tests/test_source_rounded_boxes.cpp)
    target_link_libraries(aether_source_rounded_boxes_test PRIVATE AetherUI::Core)
    target_compile_options(aether_source_rounded_boxes_test PRIVATE -Wall -Wextra -Werror -pedantic)
    add_test(NAME aether.source-rounded-boxes COMMAND aether_source_rounded_boxes_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
endif()

if(AETHERUI_BUILD_TESTS)
    add_executable(aether_source_rounded_policy_test tests/test_source_rounded_policy.cpp
        src/style_runtime/style_runtime_core.cpp
        $<TARGET_OBJECTS:aether_rule_index_test_core>)
    target_include_directories(aether_source_rounded_policy_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_source_rounded_policy_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_source_rounded_policy_test PRIVATE -Wall -Wextra -pedantic -ffp-contract=off)
    target_link_libraries(aether_source_rounded_policy_test PRIVATE Threads::Threads)
    add_test(NAME aether.source-rounded-policy COMMAND aether_source_rounded_policy_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fonts/DejaVuSans-Bold.ttf")
endif()

# P0-12: formerly unregistered engine-logic tests. They use internal
# (non-exported) core symbols, so they link a private object copy of the core
# sources (same idea as aether_background_image_test_core, but with flags that
# MSVC accepts). They rely on assert()/#error NDEBUG, hence -UNDEBUG.
if(AETHERUI_BUILD_TESTS)
    get_target_property(p0_12_core_sources aether_core SOURCES)
    add_library(aether_p0_12_test_core OBJECT ${p0_12_core_sources})
    target_include_directories(aether_p0_12_test_core PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_p0_12_test_core PRIVATE AETHER_EXPORTS)
    if(MSVC)
        set(p0_12_test_options /UNDEBUG)
    else()
        set(p0_12_test_options -ffp-contract=off -UNDEBUG)
    endif()
    foreach(p0_12_test
            text_request contextual_math contextual_math_state h4_layout
            typography_same_stage typography_same_stage_runtime)
        string(REPLACE "_" "-" p0_12_name "${p0_12_test}")
        add_executable(aether_${p0_12_test}_test tests/test_${p0_12_test}.cpp
            $<TARGET_OBJECTS:aether_p0_12_test_core>)
        target_include_directories(aether_${p0_12_test}_test PRIVATE include src src/rendering/preparation/include)
        target_compile_definitions(aether_${p0_12_test}_test PRIVATE AETHER_EXPORTS)
        target_compile_options(aether_${p0_12_test}_test PRIVATE ${p0_12_test_options})
        target_link_libraries(aether_${p0_12_test}_test PRIVATE Threads::Threads)
        if(p0_12_test STREQUAL "text_request")
            target_sources(aether_${p0_12_test}_test PRIVATE src/rendering/text/text_request.cpp)
        endif()
        add_test(NAME aether.${p0_12_name} COMMAND aether_${p0_12_test}_test)
    endforeach()

    # The coverage test #includes style_runtime_core.cpp itself, so it links
    # the core objects without that translation unit.
    add_executable(aether_typography_same_stage_coverage_test tests/test_typography_same_stage_coverage.cpp
        $<FILTER:$<TARGET_OBJECTS:aether_p0_12_test_core>,EXCLUDE,style_runtime_core>)
    target_include_directories(aether_typography_same_stage_coverage_test PRIVATE include src src/rendering/preparation/include)
    target_compile_definitions(aether_typography_same_stage_coverage_test PRIVATE AETHER_EXPORTS)
    target_compile_options(aether_typography_same_stage_coverage_test PRIVATE ${p0_12_test_options})
    target_link_libraries(aether_typography_same_stage_coverage_test PRIVATE Threads::Threads)
    add_test(NAME aether.typography-same-stage-coverage COMMAND aether_typography_same_stage_coverage_test)

    # Compile-fail guards: every write through a frozen metadata reference must
    # be rejected by the compiler (see the header of the source file). A case
    # passes only if the compiler reports a real error (not a missing include),
    # so a broken toolchain cannot pass it by accident.
    foreach(p0_12_neg RANGE 1 8)
        if(MSVC)
            add_test(NAME aether.frozen-runtime-metadata-negative-${p0_12_neg}
                COMMAND ${CMAKE_CXX_COMPILER} /nologo /std:c++20 /EHsc /Zs /utf-8
                    /DFROZEN_METADATA_NEGATIVE=${p0_12_neg}
                    /I${CMAKE_CURRENT_SOURCE_DIR}/include /I${CMAKE_CURRENT_SOURCE_DIR}/src
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/frozen_runtime_metadata_negative.cpp)
            set_tests_properties(aether.frozen-runtime-metadata-negative-${p0_12_neg} PROPERTIES
                PASS_REGULAR_EXPRESSION "error C[23][0-9][0-9][0-9]")
        else()
            add_test(NAME aether.frozen-runtime-metadata-negative-${p0_12_neg}
                COMMAND ${CMAKE_CXX_COMPILER} -std=c++20 -fsyntax-only
                    -DFROZEN_METADATA_NEGATIVE=${p0_12_neg}
                    -I${CMAKE_CURRENT_SOURCE_DIR}/include -I${CMAKE_CURRENT_SOURCE_DIR}/src
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/frozen_runtime_metadata_negative.cpp)
            set_tests_properties(aether.frozen-runtime-metadata-negative-${p0_12_neg} PROPERTIES
                PASS_REGULAR_EXPRESSION "frozen_runtime_metadata_negative.cpp:[0-9]+:[0-9]+: error: ")
        endif()
    endforeach()
endif()

# MSVC: varias pruebas ponen opciones de GCC/Clang por objetivo sin if(NOT MSVC)
# (-Wall -Wextra -pedantic -ffp-contract=off ...). cl rechaza /Wextra (D8021) y el
# objetivo no compila. Aqui se quitan esas opciones en MSVC; -UNDEBUG se conserva
# (cl lo acepta). /fp:precise de MSVC no contrae a FMA, equivalente a -ffp-contract=off.
if(MSVC)
    get_property(_aether_msvc_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_aether_t IN LISTS _aether_msvc_targets)
        get_target_property(_aether_type ${_aether_t} TYPE)
        if(_aether_type STREQUAL "INTERFACE_LIBRARY" OR _aether_type STREQUAL "UTILITY")
            continue()
        endif()
        get_target_property(_aether_opts ${_aether_t} COMPILE_OPTIONS)
        if(_aether_opts)
            list(REMOVE_ITEM _aether_opts -Wall -Wextra -pedantic -Werror -ffp-contract=off
                -fno-lto -ffunction-sections -fdata-sections -g -fno-omit-frame-pointer -fno-pie)
            set_property(TARGET ${_aether_t} PROPERTY COMPILE_OPTIONS "${_aether_opts}")
        endif()
    endforeach()
endif()
