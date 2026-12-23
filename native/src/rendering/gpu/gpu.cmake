# Render propio, Fase 6: backend GPU con Direct3D 11.
#
# Lo incluye el CMakeLists.txt raíz. Dos partes:
#  - Pruebas que no necesitan GPU ni Windows (siempre que AETHERUI_BUILD_TESTS):
#    codificador del cuadro resuelto a lista de dibujo, emulación del shader
#    contra la CPU y comprobación de que los shaders compilados que van en el
#    repositorio corresponden a sus fuentes.
#  - Con AETHER_GPU_D3D11=ON en Windows (MSVC o MinGW): la biblioteca estática
#    aether_gpu_d3d11, la autocomprobación gpu_d3d11_selftest, la demostración
#    gpu_d3d11_demo y la herramienta hlslc, que regenera los shaders con el
#    compilador de Windows (objetivo aether_gpu_regenerate_shaders).
#
# Con AETHER_GPU_D3D11, el núcleo (aether_core) enlaza aether_gpu_d3d11 para
# la superficie con GPU (T6.16, src/abi/aether_gpu_surface.cpp).

set(AETHER_GPU_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(AETHER_GPU_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")

set(AETHER_GPU_CPU_REFERENCE
    "${AETHER_GPU_ROOT}/src/rendering/software/software_renderer.cpp"
    "${AETHER_GPU_ROOT}/src/rendering/native_frame.cpp"
    "${AETHER_GPU_ROOT}/src/rendering/preparation/aether_command_source.cpp"
    "${AETHER_GPU_ROOT}/src/rendering/preparation/paint_snapshot.cpp"
    "${AETHER_GPU_ROOT}/src/rendering/preparation/preparation_metrics.cpp")

function(aether_gpu_target_defaults target)
    target_include_directories(${target} PRIVATE
        "${AETHER_GPU_ROOT}/src"
        "${AETHER_GPU_ROOT}/src/rendering/preparation/include"
        "${AETHER_GPU_ROOT}/include")
    target_compile_features(${target} PRIVATE cxx_std_20)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8 /fp:precise)
    else()
        # Sin FMA implícito: la emulación tiene que hacer las mismas
        # operaciones que el shader y que la CPU.
        target_compile_options(${target} PRIVATE -ffp-contract=off)
    endif()
endfunction()

if(AETHERUI_BUILD_TESTS)
    # T6.1/T6.4 sin GPU: cuadro resuelto -> lista de dibujo -> emulación del
    # pixel shader, comparado con la CPU en las escenas de tests/gpu_scenes.h.
    add_executable(aether_gpu_encoder_test
        "${AETHER_GPU_ROOT}/tests/test_gpu_encoder.cpp"
        "${AETHER_GPU_DIR}/encoder.cpp"
        "${AETHER_GPU_DIR}/emulator.cpp"
        ${AETHER_GPU_CPU_REFERENCE})
    aether_gpu_target_defaults(aether_gpu_encoder_test)
    add_test(NAME aether.gpu-encoder COMMAND aether_gpu_encoder_test)

    # T6.17: repintado parcial, el mismo cuadro que el entero con cualquier
    # número de búferes de intercambio.
    add_executable(aether_gpu_damage_test
        "${AETHER_GPU_ROOT}/tests/test_gpu_damage.cpp"
        "${AETHER_GPU_DIR}/encoder.cpp"
        "${AETHER_GPU_DIR}/emulator.cpp"
        "${AETHER_GPU_DIR}/list_damage.cpp"
        ${AETHER_GPU_CPU_REFERENCE})
    aether_gpu_target_defaults(aether_gpu_damage_test)
    find_package(Threads REQUIRED)
    target_link_libraries(aether_gpu_damage_test PRIVATE Threads::Threads)
    add_test(NAME aether.gpu-damage COMMAND aether_gpu_damage_test)

    # T6.3: el DXBC embebido corresponde a las fuentes HLSL actuales.
    add_executable(aether_gpu_shader_sources_test "${AETHER_GPU_ROOT}/tests/test_gpu_shader_sources.cpp")
    aether_gpu_target_defaults(aether_gpu_shader_sources_test)
    add_test(NAME aether.gpu-shader-sources COMMAND aether_gpu_shader_sources_test "${AETHER_GPU_DIR}/shaders")
endif()

if(AETHER_GPU_D3D11)
    if(NOT WIN32)
        message(FATAL_ERROR "AETHER_GPU_D3D11 necesita Windows o una cadena cruzada MinGW (cmake/toolchains/mingw-w64-x86_64.cmake)")
    endif()
    add_library(aether_gpu_d3d11 STATIC
        "${AETHER_GPU_DIR}/encoder.cpp"
        "${AETHER_GPU_DIR}/list_damage.cpp"
        "${AETHER_GPU_DIR}/d3d11/d3d11_device.cpp")
    aether_gpu_target_defaults(aether_gpu_d3d11)
    target_link_libraries(aether_gpu_d3d11 PUBLIC d3d11 dxgi)

    add_executable(gpu_d3d11_selftest
        "${AETHER_GPU_ROOT}/tests/gpu_d3d11_selftest.cpp"
        "${AETHER_GPU_DIR}/emulator.cpp"
        ${AETHER_GPU_CPU_REFERENCE})
    aether_gpu_target_defaults(gpu_d3d11_selftest)
    target_link_libraries(gpu_d3d11_selftest PRIVATE aether_gpu_d3d11 user32 gdi32)

    add_executable(gpu_d3d11_demo
        "${AETHER_GPU_ROOT}/tests/gpu_d3d11_demo.cpp"
        "${AETHER_GPU_ROOT}/src/rendering/preparation/paint_snapshot.cpp"
        "${AETHER_GPU_ROOT}/src/rendering/preparation/preparation_metrics.cpp")
    aether_gpu_target_defaults(gpu_d3d11_demo)
    target_link_libraries(gpu_d3d11_demo PRIVATE aether_gpu_d3d11 user32 gdi32)

    # T6.16: la superficie con GPU por la ABI pública, en una ventana real.
    add_executable(gpu_surface_check "${AETHER_GPU_ROOT}/tests/gpu_surface_check.cpp")
    aether_gpu_target_defaults(gpu_surface_check)
    target_link_libraries(gpu_surface_check PRIVATE aether_core user32 gdi32)

    if(MINGW)
        # Ejecutables sueltos, sin DLL de MinGW al lado (gpu_surface_check
        # necesita además el núcleo, aether_core, junto a él).
        foreach(t gpu_d3d11_selftest gpu_d3d11_demo gpu_surface_check)
            target_link_options(${t} PRIVATE -static)
        endforeach()
    endif()

    if(AETHERUI_BUILD_TESTS)
        # Solo en una máquina Windows con Direct3D 11 (o WARP).
        add_test(NAME aether.gpu-d3d11-selftest COMMAND gpu_d3d11_selftest --no-window)
    endif()

    # Compilador de shaders: en Windows usa d3dcompiler_47 del sistema.
    add_executable(aether_hlslc "${AETHER_GPU_DIR}/hlslc/hlslc.cpp")
    target_compile_features(aether_hlslc PRIVATE cxx_std_20)
    target_link_libraries(aether_hlslc PRIVATE d3dcompiler)
    if(MINGW)
        target_link_options(aether_hlslc PRIVATE -static)
    endif()
    set(_shaders "${AETHER_GPU_DIR}/shaders")
    add_custom_target(aether_gpu_regenerate_shaders
        COMMAND aether_hlslc shape.hlsl vs_main vs_5_0 shape_vs compiled/shape_vs.h
        COMMAND aether_hlslc shape.hlsl ps_main ps_5_0 shape_ps compiled/shape_ps.h
        COMMAND aether_hlslc composite.hlsl vs_main vs_5_0 composite_vs compiled/composite_vs.h
        COMMAND aether_hlslc composite.hlsl ps_main ps_5_0 composite_ps compiled/composite_ps.h
        WORKING_DIRECTORY "${_shaders}"
        COMMENT "Regenerando gpu/shaders/compiled con d3dcompiler_47"
        VERBATIM)
endif()
