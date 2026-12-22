#!/bin/sh
# Regenera los shaders compilados (DXBC) del backend Direct3D 11 en
# native/src/rendering/gpu/shaders/compiled/.
#
# En Windows: ejecutar desde MSYS2 o Git Bash con hlslc.exe ya construido
#   (target aether_hlslc, se enlaza con d3dcompiler_47 del sistema).
# En Linux: usa hlslc.exe bajo Wine, que trae su propio d3dcompiler_47
#   (vkd3d-shader). Variable HLSLC con la orden a usar, por ejemplo
#   HLSLC="wine /ruta/hlslc.exe".
#
# Cada cabecera guarda el hash FNV-1a de cada fuente incluida; la prueba
# test_gpu_shader_sources de Linux falla si una fuente cambia sin regenerar.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
src="$here/src/rendering/gpu/shaders"
out="$src/compiled"
HLSLC=${HLSLC:-hlslc.exe}
mkdir -p "$out"
run() { # fuente entrada perfil nombre salida
  # Wine no entiende rutas POSIX en los argumentos: se ejecuta en el directorio de las fuentes.
  (cd "$src" && $HLSLC "$1" "$2" "$3" "$4" "compiled/$5") || { echo "fallo al compilar $1:$2" >&2; exit 1; }
}
run shape.hlsl vs_main vs_5_0 shape_vs shape_vs.h
run shape.hlsl ps_main ps_5_0 shape_ps shape_ps.h
run shape.hlsl ps_border ps_5_0 border_ps border_ps.h
run border_arc.hlsl ps_border ps_5_0 border_arc_ps border_arc_ps.h
run shape_clip.hlsl ps_main ps_5_0 shape_clip_ps shape_clip_ps.h
run shape_clip.hlsl ps_border ps_5_0 border_clip_ps border_clip_ps.h
run border_arc_clip.hlsl ps_border ps_5_0 border_arc_clip_ps border_arc_clip_ps.h
run shape.hlsl ps_glyph ps_5_0 glyph_ps glyph_ps.h
run shape_clip.hlsl ps_glyph ps_5_0 glyph_clip_ps glyph_clip_ps.h
run shape.hlsl ps_gradient ps_5_0 gradient_ps gradient_ps.h
run shape_clip.hlsl ps_gradient ps_5_0 gradient_clip_ps gradient_clip_ps.h
run shape.hlsl ps_shadow ps_5_0 shadow_ps shadow_ps.h
run shape_clip.hlsl ps_shadow ps_5_0 shadow_clip_ps shadow_clip_ps.h
run shape.hlsl ps_image ps_5_0 image_ps image_ps.h
run shape_clip.hlsl ps_image ps_5_0 image_clip_ps image_clip_ps.h
run composite.hlsl vs_main vs_5_0 composite_vs composite_vs.h
run composite.hlsl ps_main ps_5_0 composite_ps composite_ps.h
run backdrop.hlsl ps_over ps_5_0 backdrop_over_ps backdrop_over_ps.h
run backdrop.hlsl ps_colors ps_5_0 backdrop_colors_ps backdrop_colors_ps.h
run backdrop.hlsl ps_halve ps_5_0 backdrop_halve_ps backdrop_halve_ps.h
run backdrop.hlsl ps_gauss_h ps_5_0 backdrop_gauss_h_ps backdrop_gauss_h_ps.h
run backdrop.hlsl ps_gauss_v ps_5_0 backdrop_gauss_v_ps backdrop_gauss_v_ps.h
run backdrop_shape.hlsl ps_backdrop ps_5_0 backdrop_shape_ps backdrop_shape_ps.h
run backdrop_shape_clip.hlsl ps_backdrop ps_5_0 backdrop_shape_clip_ps backdrop_shape_clip_ps.h
echo "shaders regenerados en $out"
