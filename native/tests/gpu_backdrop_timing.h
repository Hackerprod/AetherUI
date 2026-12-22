// T6.11: tiempo del filtro de fondo en la GPU y en la CPU, para
// gpu_d3d11_selftest. Un filtro que cubre la ventana (el peor caso: un diálogo
// con el fondo desenfocado) y un panel de 560x320, a 1920x1080 y a 3840x2160.
// El de la GPU sale de sus consultas de tiempo (todas las pasadas del filtro);
// el de la CPU, de pintar el cuadro con el filtro menos pintarlo sin él, sin
// aprovechar nada del cuadro anterior.
#ifndef AETHER_TESTS_GPU_BACKDROP_TIMING_H
#define AETHER_TESTS_GPU_BACKDROP_TIMING_H
#include "../src/rendering/gpu/encoder.h"
#include "../src/rendering/gpu/rhi/device.h"
#include "../src/rendering/resolved/resolve.h"
#include "../src/rendering/software/software_renderer.h"
#include "gpu_scenes.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <variant>
#include <vector>

namespace aether::rendering::gpu_backdrop_timing {
namespace p = aether::rendering::preparation;

// Falso si algo no se pudo pintar.
inline bool run(gpu::Device& device) {
  struct Case { const char* what; std::vector<p::FilterStep> steps; };
  const Case cases[] = {{"blur 2px", {{0, 2}}},   {"blur 6px", {{0, 6}}},   {"blur 8px", {{0, 8}}},
                        {"blur 16px", {{0, 16}}}, {"blur 40px", {{0, 40}}}, {"saturate", {{3, 1.8f}}}};
  bool ok = true;
  std::printf("filtro de fondo, ms por filtro (gpu / cpu):\n");
  for (const auto& size : {std::pair{1920, 1080}, std::pair{3840, 2160}}) {
    const float w = float(size.first), h = float(size.second);
    gpu::DeviceStatus status{};
    auto target = device.create_offscreen(std::uint32_t(w), std::uint32_t(h), status);
    if (!target) return false;
    for (const bool full : {true, false}) {
      const p::Rect box = full ? p::Rect{0, 0, w, h} : p::Rect{(w - 560) / 2, (h - 320) / 2, 560, 320};
      std::printf("  %dx%d, %s:", size.first, size.second, full ? "toda la ventana" : "panel de 560x320");
      double base = 0;
      for (int k = -1; k < int(std::size(cases)); ++k) {
        p::LinearGradientFill sky{};
        sky.rect = sky.gradient_rect = {0, 0, w, h};
        sky.direction_y = 1;
        sky.stops = {{0, {.2f, .4f, .9f, 1}}, {1, {.95f, .8f, .7f, 1}}};
        std::vector<p::Command> cmds{sky};
        for (int i = 0; i < 200; ++i)
          cmds.push_back(p::Fill{{float(i % 20) * w / 20 + 5, float(i / 20) * h / 10 + 5, w / 25, h / 14}, {}, {i % 3 * .4f, i % 5 * .2f, .3f, 1}});
        if (k >= 0) cmds.push_back(p::BackdropFilter{box, full ? p::Radii{} : gpu_scenes::radii(16), cases[k].steps});
        auto prepared = p::prepare(p::Snapshot{std::move(cmds)});
        if (!std::holds_alternative<p::PreparedFrame>(prepared)) return false;
        const auto& frame = std::get<p::PreparedFrame>(prepared);
        FrameStore store;
        if (store.resize({size.first, size.second, 1}) != FrameStatus::ok) return false;
        std::vector<double> cpu;
        for (int i = 0; i < 5; ++i) {
          const auto t0 = std::chrono::steady_clock::now();
          const auto r = software::render(store, frame);
          cpu.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
          if (r.status != software::Status::ok) return false;
        }
        std::sort(cpu.begin(), cpu.end());
        if (k < 0) { base = cpu[2]; continue; }
        auto resolved = resolved::resolve(frame, std::uint32_t(w), std::uint32_t(h), 1);
        gpu::DrawList list;
        if (!std::holds_alternative<resolved::Frame>(resolved) ||
            gpu::encode(std::get<resolved::Frame>(resolved), list).status != gpu::EncodeStatus::ok)
          return false;
        device.set_gpu_timing(gpu::GpuTimingMode::per_batch);
        std::vector<double> times;
        std::vector<std::uint8_t> pixels;
        for (int i = 0; i < 4; ++i) {
          for (int j = 0; j < 4; ++j) ok = device.render(list, *target) == gpu::DeviceStatus::ok && ok;
          ok = target->read_pixels(pixels) == gpu::DeviceStatus::ok && ok;  // espera a la GPU
          gpu::GpuTiming t;
          if (device.latest_gpu_timing(t)) times.push_back(t.kind_ms[gpu::gpu_timing_backdrop]);
        }
        device.set_gpu_timing(gpu::GpuTimingMode::off);
        std::sort(times.begin(), times.end());
        std::printf(" %s %.2f / %.2f;", cases[k].what, times.empty() ? -1.0 : times[times.size() / 2], cpu[2] - base);
      }
      std::printf("\n");
    }
  }
  return ok;
}

}  // namespace aether::rendering::gpu_backdrop_timing
#endif
