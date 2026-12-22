// Pasadas intermedias del filtro de fondo (T6.11): cada una llena un rectángulo
// de una textura de trabajo con el triángulo de composite.hlsl (vs_main).
float ae_data(uint i) { return 0.0f; }

#include "coverage.hlsli"
#include "backdrop_pass.hlsli"

int bd_x(float4 p) { return int(floor(p.x)) + bd_target.x; }
int bd_y(float4 p) { return int(floor(p.y)) + bd_target.y; }

// La capa abierta sobre lo de debajo (con mezcla ONE / INV_SRC_ALPHA).
float4 ps_over(float4 p : SV_Position) : SV_Target { return bd_output(ae_bd_cell(bd_input(), bd_x(p), bd_y(p))); }
float4 ps_colors(float4 p : SV_Position) : SV_Target {
  return bd_output(ae_bd_colors(ae_bd_cell(bd_input(), bd_x(p), bd_y(p)), bd_counts.x));
}
float4 ps_halve(float4 p : SV_Position) : SV_Target { return bd_output(ae_bd_halve(bd_input(), bd_x(p), bd_y(p))); }
float4 ps_gauss_h(float4 p : SV_Position) : SV_Target {
  return bd_output(ae_bd_gauss(bd_input(), bd_target.z, bd_x(p), bd_y(p), 1, 0));
}
float4 ps_gauss_v(float4 p : SV_Position) : SV_Target {
  return bd_output(ae_bd_gauss(bd_input(), bd_target.z, bd_x(p), bd_y(p), 0, 1));
}
