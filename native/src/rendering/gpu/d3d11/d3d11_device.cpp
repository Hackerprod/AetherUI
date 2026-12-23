// Dispositivo Direct3D 11 del backend GPU (T6.1, T6.2, T6.3). Ver d3d11_device.h.
//
// Por cuadro: una subida del búfer de instancias (las figuras de la lista, no
// píxeles), una limpieza del destino y una llamada de dibujo por tramo de
// figuras y por composición de capa. Nada se lee de vuelta salvo en
// OffscreenTarget::read_pixels, que es solo para pruebas.
//
// Estados fijos: tira de triángulos, sin búfer de índices ni de profundidad,
// sin recorte por tijera (cada figura ya trae su recorte), sin descarte de
// caras y mezcla ONE / INV_SRC_ALPHA en color y alfa, que con los valores del
// pixel shader reproduce src + mul(dst, 255 - sa) de la CPU.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "d3d11_device.h"

#include "../backdrop_passes.h"
#include "../gpu_capabilities.h"
#include "../shaders/compiled/backdrop_colors_ps.h"
#include "../shaders/compiled/backdrop_gauss_h_ps.h"
#include "../shaders/compiled/backdrop_gauss_v_ps.h"
#include "../shaders/compiled/backdrop_halve_ps.h"
#include "../shaders/compiled/backdrop_over_ps.h"
#include "../shaders/compiled/backdrop_shape_clip_ps.h"
#include "../shaders/compiled/backdrop_shape_ps.h"
#include "../shaders/compiled/composite_ps.h"
#include "../shaders/compiled/composite_vs.h"
#include "../shaders/compiled/shape_ps.h"
#include "../shaders/compiled/border_ps.h"
#include "../shaders/compiled/border_arc_clip_ps.h"
#include "../shaders/compiled/border_arc_ps.h"
#include "../shaders/compiled/border_clip_ps.h"
#include "../shaders/compiled/shape_clip_ps.h"
#include "../shaders/compiled/glyph_ps.h"
#include "../shaders/compiled/glyph_clip_ps.h"
#include "../shaders/compiled/gradient_ps.h"
#include "../shaders/compiled/gradient_clip_ps.h"
#include "../shaders/compiled/shadow_ps.h"
#include "../shaders/compiled/shadow_clip_ps.h"
#include "../shaders/compiled/image_ps.h"
#include "../shaders/compiled/image_clip_ps.h"
#include "../shaders/compiled/shape_vs.h"

#include <d3d11.h>
#include <d3d11_1.h>
#include <d3d11sdklayers.h>
#include <dxgi1_2.h>
#include <dxgi1_5.h>
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace aether::rendering::gpu::d3d11 {
namespace {

// Puntero COM mínimo (sin WRL, para no depender de su disponibilidad en MinGW).
template <class T>
class Com {
 public:
  Com() = default;
  Com(const Com& o) : p_(o.p_) { if (p_) p_->AddRef(); }
  Com(Com&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  Com& operator=(Com o) noexcept { std::swap(p_, o.p_); return *this; }
  ~Com() { reset(); }
  void reset() { if (p_) { p_->Release(); p_ = nullptr; } }
  T* get() const { return p_; }
  T* operator->() const { return p_; }
  T** put() { reset(); return &p_; }
  explicit operator bool() const { return p_ != nullptr; }
  template <class U>
  Com<U> as() const {
    Com<U> u;
    if (p_) p_->QueryInterface(__uuidof(U), reinterpret_cast<void**>(u.put()));
    return u;
  }
 private:
  T* p_{};
};

DeviceStatus status_of(HRESULT hr) {
  if (SUCCEEDED(hr)) return DeviceStatus::ok;
  if (hr == E_OUTOFMEMORY) return DeviceStatus::out_of_memory;
  if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG ||
      hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR)
    return DeviceStatus::device_lost;
  if (hr == E_INVALIDARG) return DeviceStatus::invalid;
  return DeviceStatus::failed;
}

std::string utf8(const wchar_t* text) {
  const int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  if (n <= 1) return {};
  std::string out(std::size_t(n - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), n, nullptr, nullptr);
  return out;
}

struct FrameConstants {
  float target_size[2];
  std::uint32_t first_shape;
  std::uint32_t layer_opacity;
};
static_assert(sizeof(FrameConstants) == 16);

// Textura de color con su vista de destino (y de recurso si es una capa).
struct Surface {
  Com<ID3D11Texture2D> texture;
  Com<ID3D11RenderTargetView> rtv;
  Com<ID3D11ShaderResourceView> srv;
};

class D3D11Device;

class D3D11Offscreen final : public OffscreenTarget {
 public:
  D3D11Offscreen(D3D11Device& device, std::uint32_t w, std::uint32_t h) : device_(device), width_(w), height_(h) {}
  std::uint32_t width() const noexcept override { return width_; }
  std::uint32_t height() const noexcept override { return height_; }
  DeviceStatus read_pixels(std::vector<std::uint8_t>& bgra) override;
  Surface surface;
  Com<ID3D11Texture2D> staging;
 private:
  D3D11Device& device_;
  std::uint32_t width_, height_;
};

class D3D11Swapchain final : public SwapchainTarget {
 public:
  D3D11Swapchain(D3D11Device& device, std::uint32_t w, std::uint32_t h) : device_(device), width_(w), height_(h) {}
  std::uint32_t width() const noexcept override { return width_; }
  std::uint32_t height() const noexcept override { return height_; }
  DeviceStatus resize(std::uint32_t width, std::uint32_t height) override;
  DeviceStatus present(PresentMode mode) override;
  const char* model() const noexcept override { return model_; }
  DeviceStatus bind_back_buffer();
  Com<IDXGISwapChain> chain;
  Com<ID3D11RenderTargetView> rtv;
  std::uint32_t buffer_age() const noexcept override { return preserved && presents_ >= buffers ? buffers : 0; }
  DeviceStatus present_region(PresentMode mode, const PaintRegion& changed) override;
  bool shown() const noexcept override { return shown_; }
  DeviceStatus read_back_buffer(std::vector<std::uint8_t>& bgra) override;
  Com<IDXGISwapChain1> chain1;
  static constexpr std::uint32_t buffers = 2;
  // FLIP_SEQUENTIAL: cada búfer conserva lo que se pintó en él, y con dos
  // búferes el trasero guarda el cuadro de hace dos presentaciones.
  bool preserved{};
  const char* model_{"?"};
  // Modelo flip con DXGI_FEATURE_PRESENT_ALLOW_TEARING: la cadena se crea con
  // ALLOW_TEARING y la presentación inmediata no espera al refresco.
  bool tearing{};
 private:
  DeviceStatus after_present(HRESULT hr);
  D3D11Device& device_;
  std::uint32_t width_, height_;
  std::uint32_t presents_{};  // presentaciones mostradas desde que los búferes son válidos
  bool shown_{};
  bool dirty_rects_{true};  // el sistema admite Present1 con rectángulos
};

class D3D11Device final : public Device {
 public:
  DeviceStatus create(const Options& options) {
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    if (options.debug_layer) flags |= D3D11_CREATE_DEVICE_DEBUG;
    HRESULT hr = E_FAIL;
    D3D_FEATURE_LEVEL level{};
    const auto attempt = [&](D3D_DRIVER_TYPE type) {
      hr = D3D11CreateDevice(nullptr, type, nullptr, flags, levels, UINT(std::size(levels)), D3D11_SDK_VERSION, device_.put(), &level,
                             context_.put());
      // Sistemas sin 11_1 en el runtime responden E_INVALIDARG a la lista con 11_1.
      if (hr == E_INVALIDARG)
        hr = D3D11CreateDevice(nullptr, type, nullptr, flags, levels + 1, 1, D3D11_SDK_VERSION, device_.put(), &level, context_.put());
      return SUCCEEDED(hr);
    };
    bool created = false;
    if (options.adapter != Adapter::warp) created = attempt(D3D_DRIVER_TYPE_HARDWARE);
    if (!created && options.adapter != Adapter::hardware) created = attempt(D3D_DRIVER_TYPE_WARP);
    if (!created) {
      info_.last_error = std::uint32_t(hr);
      return hr == DXGI_ERROR_UNSUPPORTED ? DeviceStatus::unsupported : status_of(hr);
    }
    info_.api = "Direct3D 11";
    info_.feature_level = std::uint32_t(level);
    if (auto dxgi = device_.as<IDXGIDevice>()) {
      Com<IDXGIAdapter> adapter;
      if (SUCCEEDED(dxgi->GetAdapter(adapter.put()))) {
        DXGI_ADAPTER_DESC desc{};
        if (SUCCEEDED(adapter->GetDesc(&desc))) {
          info_.adapter = utf8(desc.Description);
          info_.vendor_id = desc.VendorId;
          info_.device_id = desc.DeviceId;
          info_.dedicated_video_memory = desc.DedicatedVideoMemory;
          // WARP se presenta como "Microsoft Basic Render Driver" (vendor 0x1414, device 0x8c).
          info_.software = desc.VendorId == 0x1414 && desc.DeviceId == 0x8c;
        }
        adapter->GetParent(__uuidof(IDXGIFactory), reinterpret_cast<void**>(factory_.put()));
      }
    }
    if (options.debug_layer) info_queue_ = device_.as<ID3D11InfoQueue>();
    return create_pipeline();
  }

  resolved::BackendCapabilities capabilities() const noexcept override { return gpu_capabilities; }
  const DeviceInfo& info() const noexcept override { return info_; }

  std::unique_ptr<OffscreenTarget> create_offscreen(std::uint32_t w, std::uint32_t h, DeviceStatus& status) override {
    status = DeviceStatus::invalid;
    if (!valid_size(w, h)) return nullptr;
    auto t = std::make_unique<D3D11Offscreen>(*this, w, h);
    status = create_surface(w, h, false, t->surface);
    if (status != DeviceStatus::ok) return nullptr;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    status = check(device_->CreateTexture2D(&d, nullptr, t->staging.put()));
    return status == DeviceStatus::ok ? std::move(t) : nullptr;
  }

  std::unique_ptr<SwapchainTarget> create_swapchain(void* window, std::uint32_t w, std::uint32_t h, DeviceStatus& status) override {
    status = DeviceStatus::invalid;
    if (!window || !valid_size(w, h) || !factory_) return nullptr;
    const HWND hwnd = static_cast<HWND>(window);
    auto t = std::make_unique<D3D11Swapchain>(*this, w, h);
    // Modelo flip (T6.2): FLIP_SEQUENTIAL (Windows 8 en adelante), que conserva
    // los búferes y admite rectángulos de daño (T6.17); si no, FLIP_DISCARD, que
    // obliga a repintar entero; si ninguno está, el modelo clásico con copia del DWM.
    if (auto factory2 = factory_.as<IDXGIFactory2>()) {
      DXGI_SWAP_CHAIN_DESC1 d{};
      d.Width = w;
      d.Height = h;
      d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      d.SampleDesc.Count = 1;
      d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      d.BufferCount = D3D11Swapchain::buffers;
      d.Scaling = DXGI_SCALING_STRETCH;
      d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
      // Sin ALLOW_TEARING, el modelo flip en ventana presenta como mucho una
      // vez por refresco aunque el intervalo sea 0 (el DWM compone): la
      // presentación inmediata quedaba en unos 60 cuadros por segundo.
      BOOL allow = FALSE;
      if (auto factory5 = factory_.as<IDXGIFactory5>())
        if (FAILED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof allow))) allow = FALSE;
      if (allow) d.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
      for (const auto effect : {DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, DXGI_SWAP_EFFECT_FLIP_DISCARD}) {
        d.SwapEffect = effect;
        Com<IDXGISwapChain1> chain;
        if (SUCCEEDED(factory2->CreateSwapChainForHwnd(device_.get(), hwnd, &d, nullptr, nullptr, chain.put()))) {
          t->chain = chain.as<IDXGISwapChain>();
          t->preserved = effect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
          t->chain1 = std::move(chain);
          t->tearing = allow != FALSE;
          t->model_ = effect == DXGI_SWAP_EFFECT_FLIP_DISCARD ? (t->tearing ? "flip-discard con tearing" : "flip-discard")
                                                              : (t->tearing ? "flip-sequential con tearing" : "flip-sequential");
          break;
        }
      }
    }
    if (!t->chain) {
      DXGI_SWAP_CHAIN_DESC d{};
      d.BufferDesc.Width = w;
      d.BufferDesc.Height = h;
      d.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      d.SampleDesc.Count = 1;
      d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      d.BufferCount = 1;
      d.OutputWindow = hwnd;
      d.Windowed = TRUE;
      d.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
      status = check(factory_->CreateSwapChain(device_.get(), &d, t->chain.put()));
      if (status != DeviceStatus::ok) return nullptr;
      t->model_ = "discard";
    }
    // La ventana es del llamador: DXGI no tiene que cambiar a pantalla completa con Alt+Intro.
    factory_->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    status = t->bind_back_buffer();
    return status == DeviceStatus::ok ? std::move(t) : nullptr;
  }

  void set_gpu_timing(GpuTimingMode mode) override {
    timing_on_ = mode != GpuTimingMode::off;
    timing_detail_ = mode == GpuTimingMode::per_batch;
  }
  void set_skip_kinds(std::uint32_t mask) override { skip_kinds_ = mask; }

  bool latest_gpu_timing(GpuTiming& out) override {
    collect_timing();
    if (!have_timing_) return false;
    out = last_timing_;
    return true;
  }

  DeviceStatus upload_pixels(Target& target, const std::uint8_t* bgra, std::size_t stride) override {
    ID3D11RenderTargetView* rtv = nullptr;
    if (auto* o = dynamic_cast<D3D11Offscreen*>(&target)) rtv = o->surface.rtv.get();
    else if (auto* s = dynamic_cast<D3D11Swapchain*>(&target)) rtv = s->rtv.get();
    if (!rtv || !bgra || stride < std::size_t(target.width()) * 4 || stride > 0xffffffffu) return DeviceStatus::invalid;
    Com<ID3D11Resource> resource;
    rtv->GetResource(resource.put());
    if (!resource) return DeviceStatus::invalid;
    context_->UpdateSubresource(resource.get(), 0, nullptr, bgra, UINT(stride), 0);
    return DeviceStatus::ok;
  }

  DeviceStatus render(const DrawList& list, Target& target) override { return paint(list, nullptr, target); }
  DeviceStatus render_cut(const DrawList& list, const Cut& cut, Target& target) override {
    if (cut.regions.size() != cut.commands.size()) return DeviceStatus::invalid;
    return paint(list, &cut, target);
  }

  // Pinta la lista entera en un destino limpio o, con `cut`, solo sus cajas
  // sobre lo que el destino ya tiene.
  DeviceStatus paint(const DrawList& list, const Cut* cut, Target& target) {
    const auto& shapes = cut ? cut->shapes : list.shapes;
    const auto& commands = cut ? cut->commands : list.commands;
    ID3D11RenderTargetView* rtv = nullptr;
    if (auto* o = dynamic_cast<D3D11Offscreen*>(&target)) rtv = o->surface.rtv.get();
    else if (auto* s = dynamic_cast<D3D11Swapchain*>(&target)) rtv = s->rtv.get();
    if (!rtv || list.width != target.width() || list.height != target.height()) return DeviceStatus::invalid;
    for (const auto& c : commands)
      if (c.kind == CommandKind::shapes && (c.first > shapes.size() || c.count > shapes.size() - c.first)) return DeviceStatus::invalid;
    std::size_t depth = 0;
    for (const auto& c : commands) {
      if (c.kind == CommandKind::begin_layer) ++depth;
      else if (c.kind == CommandKind::end_layer) --depth;
      else if (c.kind == CommandKind::backdrop &&
               (c.first >= shapes.size() || c.count >= list.backdrops.size() || (list.backdrops[c.count].below_layer && depth == 0)))
        return DeviceStatus::invalid;
    }
    if (list.data.size() % 4 != 0 || list.data_texels() > std::size_t(D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) * data_width)
      return DeviceStatus::invalid;
    if (const auto s = upload_atlas(list); s != DeviceStatus::ok) return s;
    if (const auto s = upload_images(list); s != DeviceStatus::ok) return s;
    if (cut && cut->clears.empty()) return DeviceStatus::ok;  // nada que repintar
    if (const auto s = upload(shapes); s != DeviceStatus::ok) return s;
    if (const auto s = upload_data(list); s != DeviceStatus::ok) return s;
    if (const auto s = ensure_layers(list.width, list.height, list.max_layer_depth); s != DeviceStatus::ok) return s;

    auto* ctx = context_.get();
    TimingSlot* timing = begin_timing();
    const float clear[4] = {0, 0, 0, 0};
    if (cut) clear_boxes(rtv, cut->clears.data(), cut->clears.size());
    else ctx->ClearRenderTargetView(rtv, clear);
    if (timing_detail_) stamp(timing, gpu_timing_kinds - 1);
    D3D11_VIEWPORT viewport{0, 0, float(list.width), float(list.height), 0, 1};
    ctx->RSSetViewports(1, &viewport);
    ctx->RSSetState(cut ? scissor_rasterizer_.get() : rasterizer_.get());
    ctx->OMSetBlendState(blend_.get(), nullptr, 0xffffffffu);
    ctx->OMSetDepthStencilState(nullptr, 0);
    FrameConstants k{{float(list.width), float(list.height)}, 0, 255};
    ctx->UpdateSubresource(constants_.get(), 0, nullptr, &k, 0, 0);
    ID3D11Buffer* cb = constants_.get();
    ctx->VSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ctx->OMSetRenderTargets(1, &rtv, nullptr);

    std::vector<ID3D11RenderTargetView*> stack{rtv};
    bool shapes_bound = false;
    ID3D11PixelShader* bound_ps = nullptr;
    for (const auto& c : commands) {
      const PixelBox* const part = cut ? &cut->regions[std::size_t(&c - commands.data())] : nullptr;
      if (part && c.kind != CommandKind::begin_layer) {
        const D3D11_RECT scissor{part->l, part->t, part->r, part->b};
        ctx->RSSetScissorRects(1, &scissor);
      }
      if (c.kind == CommandKind::shapes) {
        if (!shapes_bound) {
          bind_shapes();
          shapes_bound = true;
          bound_ps = shape_ps_.get();
        }
        // Tramos de un solo tipo de figura: rellenos y trazos con shape_ps,
        // grupos de bordes con border_ps y, con registro de discontinuo o punteado
        // con radios, border_arc_ps, glifos (T6.5) con glyph_ps, degradados (T6.6) con gradient_ps y sombras (T6.7) con shadow_ps. Las figuras
        // dentro de un recorte con radios (T6.9) usan la variante _clip de cada
        // uno; las demás no pagan el recorte.
        const auto variant = [&](std::uint32_t i) { return shader_variant(shapes[i]); };
        ID3D11PixelShader* const pixel[shader_variants] = {
            shape_ps_.get(),          border_ps_.get(),      border_arc_ps_.get(),     glyph_ps_.get(),         gradient_ps_.get(),
            shadow_ps_.get(),         shape_clip_ps_.get(),  border_clip_ps_.get(),    border_arc_clip_ps_.get(), glyph_clip_ps_.get(),
            gradient_clip_ps_.get(),  shadow_clip_ps_.get(), image_ps_.get(),          image_clip_ps_.get()};
        std::uint32_t k = c.first;
        const std::uint32_t end = c.first + c.count;
        while (k < end) {
          const int v = variant(k);
          std::uint32_t j = k + 1;
          while (j < end && variant(j) == v) ++j;
          if ((skip_kinds_ >> v) & 1u) {  // diagnóstico: este tipo no se pinta
            k = j;
            continue;
          }
          ID3D11PixelShader* ps = pixel[v];
          if (ps != bound_ps) {
            ctx->PSSetShader(ps, nullptr, 0);
            bound_ps = ps;
          }
          ctx->DrawInstanced(4, j - k, 0, k);
          if (timing_detail_) stamp(timing, v);
          k = j;
        }
      } else if (c.kind == CommandKind::backdrop) {
        const Backdrop& b = list.backdrops[c.count];
        if (!((skip_kinds_ >> gpu_timing_backdrop) & 1u)) {
          const std::size_t top = stack.size() - 1;
          if (const auto s = draw_backdrop(b, list, c.first, shapes[c.first].clip[0] != no_clip, cut != nullptr, stack[top], b.below_layer ? stack[top - 1] : nullptr,
                                           top ? layers_[top - 1].srv.get() : nullptr);
              s != DeviceStatus::ok)
            return s;
          shapes_bound = false;
        }
        if (timing_detail_) stamp(timing, gpu_timing_backdrop);
      } else if (c.kind == CommandKind::begin_layer) {
        ID3D11RenderTargetView* layer = layers_[stack.size() - 1].rtv.get();
        if (part) clear_boxes(layer, part, 1);
        else ctx->ClearRenderTargetView(layer, clear);
        ctx->OMSetRenderTargets(1, &layer, nullptr);
        stack.push_back(layer);
      } else {
        const std::size_t depth = stack.size() - 1;  // capa que se cierra: layers_[depth - 1]
        stack.pop_back();
        ID3D11RenderTargetView* below = stack.back();
        ctx->OMSetRenderTargets(1, &below, nullptr);
        k.layer_opacity = c.opacity;
        ctx->UpdateSubresource(constants_.get(), 0, nullptr, &k, 0, 0);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(composite_vs_.get(), nullptr, 0);
        ctx->PSSetShader(composite_ps_.get(), nullptr, 0);
        ID3D11ShaderResourceView* srv = layers_[depth - 1].srv.get();
        ctx->PSSetShaderResources(0, 1, &srv);
        ctx->Draw(3, 0);
        ID3D11ShaderResourceView* none = nullptr;
        ctx->PSSetShaderResources(0, 1, &none);
        shapes_bound = false;
        if (timing_detail_) stamp(timing, gpu_timing_kinds - 1);
      }
    }
    end_timing(timing);
    ID3D11RenderTargetView* unbound = nullptr;
    ctx->OMSetRenderTargets(1, &unbound, nullptr);
    return check(device_->GetDeviceRemovedReason());
  }

  std::vector<std::string> take_messages() {
    std::vector<std::string> out;
    if (!info_queue_) return out;
    const UINT64 n = info_queue_->GetNumStoredMessages();
    for (UINT64 i = 0; i < n; ++i) {
      SIZE_T size = 0;
      if (FAILED(info_queue_->GetMessage(i, nullptr, &size)) || !size) continue;
      std::vector<char> buffer(size);
      auto* m = reinterpret_cast<D3D11_MESSAGE*>(buffer.data());
      if (SUCCEEDED(info_queue_->GetMessage(i, m, &size)) && m->Severity <= D3D11_MESSAGE_SEVERITY_WARNING)
        out.emplace_back(m->pDescription, m->DescriptionByteLength ? m->DescriptionByteLength - 1 : 0);
    }
    info_queue_->ClearStoredMessages();
    return out;
  }

  // Copia una textura BGRA8 a memoria a través de otra de lectura de su tamaño.
  DeviceStatus read_texture(ID3D11Texture2D* from, ID3D11Texture2D* staging, std::uint32_t w, std::uint32_t h, std::vector<std::uint8_t>& bgra) {
    context_->CopyResource(staging, from);
    D3D11_MAPPED_SUBRESOURCE m{};
    if (auto s = check(context_->Map(staging, 0, D3D11_MAP_READ, 0, &m)); s != DeviceStatus::ok) return s;
    bgra.resize(std::size_t(w) * h * 4);
    for (std::uint32_t y = 0; y < h; ++y)
      std::memcpy(bgra.data() + std::size_t(y) * w * 4, static_cast<const std::uint8_t*>(m.pData) + std::size_t(y) * m.RowPitch, std::size_t(w) * 4);
    context_->Unmap(staging, 0);
    return DeviceStatus::ok;
  }

  DeviceStatus check(HRESULT hr) {
    if (FAILED(hr)) info_.last_error = std::uint32_t(hr);
    return status_of(hr);
  }
  ID3D11Device* device() const { return device_.get(); }
  ID3D11DeviceContext* context() const { return context_.get(); }

 private:
  static bool valid_size(std::uint32_t w, std::uint32_t h) {
    return w > 0 && h > 0 && w <= D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION && h <= D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
  }

  DeviceStatus create_pipeline() {
    if (auto s = check(device_->CreateVertexShader(shaders::shape_vs, sizeof shaders::shape_vs, nullptr, shape_vs_.put())); s != DeviceStatus::ok) return s;
    if (auto s = check(device_->CreatePixelShader(shaders::shape_ps, sizeof shaders::shape_ps, nullptr, shape_ps_.put())); s != DeviceStatus::ok) return s;
    if (auto s = check(device_->CreatePixelShader(shaders::border_ps, sizeof shaders::border_ps, nullptr, border_ps_.put())); s != DeviceStatus::ok) return s;
    if (auto s = check(device_->CreatePixelShader(shaders::border_arc_ps, sizeof shaders::border_arc_ps, nullptr, border_arc_ps_.put())); s != DeviceStatus::ok) return s;
    if (auto s = check(device_->CreatePixelShader(shaders::shape_clip_ps, sizeof shaders::shape_clip_ps, nullptr, shape_clip_ps_.put())); s != DeviceStatus::ok) return s;
    if (auto s = check(device_->CreatePixelShader(shaders::border_clip_ps, sizeof shaders::border_clip_ps, nullptr, border_clip_ps_.put())); s != DeviceStatus::ok) return s;
    if (auto s = check(device_->CreatePixelShader(shaders::glyph_ps, sizeof shaders::glyph_ps, nullptr, glyph_ps_.put())); s != DeviceStatus::ok) return s;
    if (auto s = check(device_->CreatePixelShader(shaders::glyph_clip_ps, sizeof shaders::glyph_clip_ps, nullptr, glyph_clip_ps_.put())); s != DeviceStatus::ok)
      return s;
    if (auto s = check(device_->CreatePixelShader(shaders::gradient_ps, sizeof shaders::gradient_ps, nullptr, gradient_ps_.put())); s != DeviceStatus::ok)
      return s;
    if (auto s = check(device_->CreatePixelShader(shaders::gradient_clip_ps, sizeof shaders::gradient_clip_ps, nullptr, gradient_clip_ps_.put()));
        s != DeviceStatus::ok)
      return s;
    if (auto s = check(device_->CreatePixelShader(shaders::shadow_ps, sizeof shaders::shadow_ps, nullptr, shadow_ps_.put())); s != DeviceStatus::ok)
      return s;
    if (auto s = check(device_->CreatePixelShader(shaders::shadow_clip_ps, sizeof shaders::shadow_clip_ps, nullptr, shadow_clip_ps_.put()));
        s != DeviceStatus::ok)
      return s;
    if (auto s = check(device_->CreatePixelShader(shaders::image_ps, sizeof shaders::image_ps, nullptr, image_ps_.put())); s != DeviceStatus::ok)
      return s;
    if (auto s = check(device_->CreatePixelShader(shaders::image_clip_ps, sizeof shaders::image_clip_ps, nullptr, image_clip_ps_.put()));
        s != DeviceStatus::ok)
      return s;
    if (auto s = check(device_->CreatePixelShader(shaders::border_arc_clip_ps, sizeof shaders::border_arc_clip_ps, nullptr, border_arc_clip_ps_.put()));
        s != DeviceStatus::ok)
      return s;
    if (auto s = check(device_->CreateVertexShader(shaders::composite_vs, sizeof shaders::composite_vs, nullptr, composite_vs_.put())); s != DeviceStatus::ok)
      return s;
    if (auto s = check(device_->CreatePixelShader(shaders::composite_ps, sizeof shaders::composite_ps, nullptr, composite_ps_.put())); s != DeviceStatus::ok)
      return s;
    // T6.11: filtro de fondo.
    const struct { const void* code; std::size_t size; Com<ID3D11PixelShader>* to; } backdrops[] = {
        {shaders::backdrop_over_ps, sizeof shaders::backdrop_over_ps, &backdrop_over_ps_},
        {shaders::backdrop_colors_ps, sizeof shaders::backdrop_colors_ps, &backdrop_pass_ps_[int(BackdropPassKind::colors)]},
        {shaders::backdrop_halve_ps, sizeof shaders::backdrop_halve_ps, &backdrop_pass_ps_[int(BackdropPassKind::halve)]},
        {shaders::backdrop_gauss_h_ps, sizeof shaders::backdrop_gauss_h_ps, &backdrop_pass_ps_[int(BackdropPassKind::gauss_h)]},
        {shaders::backdrop_gauss_v_ps, sizeof shaders::backdrop_gauss_v_ps, &backdrop_pass_ps_[int(BackdropPassKind::gauss_v)]},
        {shaders::backdrop_shape_ps, sizeof shaders::backdrop_shape_ps, &backdrop_shape_ps_},
        {shaders::backdrop_shape_clip_ps, sizeof shaders::backdrop_shape_clip_ps, &backdrop_shape_clip_ps_}};
    for (const auto& p : backdrops)
      if (auto s = check(device_->CreatePixelShader(p.code, p.size, nullptr, p.to->put())); s != DeviceStatus::ok) return s;
    {
      D3D11_BUFFER_DESC d{};
      d.ByteWidth = sizeof(BackdropConstants);
      d.Usage = D3D11_USAGE_DEFAULT;
      d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
      if (auto s = check(device_->CreateBuffer(&d, nullptr, backdrop_constants_.put())); s != DeviceStatus::ok) return s;
      // La figura sustituye el destino en la parte que cubre: la salida 1 del
      // shader es la cobertura.
      D3D11_BLEND_DESC m{};
      auto& t = m.RenderTarget[0];
      t.BlendEnable = TRUE;
      t.SrcBlend = t.SrcBlendAlpha = D3D11_BLEND_ONE;
      t.DestBlend = D3D11_BLEND_INV_SRC1_COLOR;
      t.DestBlendAlpha = D3D11_BLEND_INV_SRC1_ALPHA;
      t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
      t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
      if (auto s = check(device_->CreateBlendState(&m, backdrop_blend_.put())); s != DeviceStatus::ok) return s;
    }
    // Atributos por instancia en el orden y con los desplazamientos de ShapeInstance.
    const auto f4 = DXGI_FORMAT_R32G32B32A32_FLOAT;
    const D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"RECT", 0, f4, 0, UINT(offsetof(ShapeInstance, rect)), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"ORIGINAL", 0, f4, 0, UINT(offsetof(ShapeInstance, original)), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"RADII_X", 0, f4, 0, UINT(offsetof(ShapeInstance, radii_x)), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"RADII_Y", 0, f4, 0, UINT(offsetof(ShapeInstance, radii_y)), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"INNER", 0, f4, 0, UINT(offsetof(ShapeInstance, inner)), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"INNER_ORIGINAL", 0, f4, 0, UINT(offsetof(ShapeInstance, inner_original)), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"INNER_RADII_X", 0, f4, 0, UINT(offsetof(ShapeInstance, inner_radii_x)), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"INNER_RADII_Y", 0, f4, 0, UINT(offsetof(ShapeInstance, inner_radii_y)), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_UINT, 0, UINT(offsetof(ShapeInstance, color)), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"FLAGS", 0, DXGI_FORMAT_R32G32B32A32_UINT, 0, UINT(offsetof(ShapeInstance, flags)), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"BOX", 0, DXGI_FORMAT_R32G32B32A32_SINT, 0, UINT(offsetof(ShapeInstance, box)), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"CLIP", 0, DXGI_FORMAT_R32G32B32A32_UINT, 0, UINT(offsetof(ShapeInstance, clip)), D3D11_INPUT_PER_INSTANCE_DATA, 1},
    };
    if (auto s = check(device_->CreateInputLayout(layout, UINT(std::size(layout)), shaders::shape_vs, sizeof shaders::shape_vs, input_layout_.put()));
        s != DeviceStatus::ok)
      return s;
    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth = sizeof(FrameConstants);
    cb.Usage = D3D11_USAGE_DEFAULT;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (auto s = check(device_->CreateBuffer(&cb, nullptr, constants_.put())); s != DeviceStatus::ok) return s;
    D3D11_BLEND_DESC b{};
    auto& rt = b.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = rt.SrcBlendAlpha = D3D11_BLEND_ONE;
    rt.DestBlend = rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (auto s = check(device_->CreateBlendState(&b, blend_.put())); s != DeviceStatus::ok) return s;
    D3D11_RASTERIZER_DESC r{};
    r.FillMode = D3D11_FILL_SOLID;
    r.CullMode = D3D11_CULL_NONE;
    r.DepthClipEnable = TRUE;
    if (auto s = check(device_->CreateRasterizerState(&r, rasterizer_.put())); s != DeviceStatus::ok) return s;
    r.ScissorEnable = TRUE;
    if (auto s = check(device_->CreateRasterizerState(&r, scissor_rasterizer_.put())); s != DeviceStatus::ok) return s;
    // Borrar cajas sueltas de un destino: ClearView, de Direct3D 11.1.
    D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
    if (SUCCEEDED(device_->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &options, sizeof options)) && options.ClearView)
      context1_ = context_.as<ID3D11DeviceContext1>();
    return DeviceStatus::ok;
  }

  // Deja a transparente unas cajas de un destino (T6.17). Sin ClearView
  // (Windows 7), sube ceros.
  void clear_boxes(ID3D11RenderTargetView* rtv, const PixelBox* boxes, std::size_t count) {
    if (!count) return;
    if (context1_) {
      const float clear[4] = {0, 0, 0, 0};
      clear_rects_.clear();
      for (std::size_t i = 0; i < count; ++i) clear_rects_.push_back({boxes[i].l, boxes[i].t, boxes[i].r, boxes[i].b});
      context1_->ClearView(rtv, clear, clear_rects_.data(), UINT(count));
      return;
    }
    Com<ID3D11Resource> resource;
    rtv->GetResource(resource.put());
    for (std::size_t i = 0; i < count; ++i) {
      const auto& b = boxes[i];
      const std::size_t stride = std::size_t(b.r - b.l) * 4;
      zeros_.assign(std::max(zeros_.size(), stride * std::size_t(b.b - b.t)), 0);
      const D3D11_BOX box{UINT(b.l), UINT(b.t), 0, UINT(b.r), UINT(b.b), 1};
      context_->UpdateSubresource(resource.get(), 0, &box, zeros_.data(), UINT(stride), 0);
    }
  }

  DeviceStatus create_surface(std::uint32_t w, std::uint32_t h, bool shader_resource, Surface& s) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | (shader_resource ? UINT(D3D11_BIND_SHADER_RESOURCE) : 0u);
    if (auto st = check(device_->CreateTexture2D(&d, nullptr, s.texture.put())); st != DeviceStatus::ok) return st;
    if (auto st = check(device_->CreateRenderTargetView(s.texture.get(), nullptr, s.rtv.put())); st != DeviceStatus::ok) return st;
    if (shader_resource) return check(device_->CreateShaderResourceView(s.texture.get(), nullptr, s.srv.put()));
    return DeviceStatus::ok;
  }

  // T6.11: textura de trabajo de al menos w x h. Crece y se reutiliza entre
  // filtros y entre cuadros.
  struct Work {
    Surface surface;
    std::uint32_t width{}, height{};
  };
  DeviceStatus ensure_work(Work& t, int w, int h, DXGI_FORMAT format) {
    if (t.surface.texture && t.width >= std::uint32_t(w) && t.height >= std::uint32_t(h)) return DeviceStatus::ok;
    constexpr std::uint32_t limit = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    const auto grown = [limit](std::uint32_t had, int need) { return std::min(limit, (std::max(had, std::uint32_t(need)) + 63u) / 64u * 64u); };
    const std::uint32_t width = grown(t.width, w), height = grown(t.height, h);
    t = {};
    D3D11_TEXTURE2D_DESC d{};
    d.Width = width;
    d.Height = height;
    d.MipLevels = d.ArraySize = 1;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (auto s = check(device_->CreateTexture2D(&d, nullptr, t.surface.texture.put())); s != DeviceStatus::ok) return s;
    if (auto s = check(device_->CreateRenderTargetView(t.surface.texture.get(), nullptr, t.surface.rtv.put())); s != DeviceStatus::ok) return s;
    if (auto s = check(device_->CreateShaderResourceView(t.surface.texture.get(), nullptr, t.surface.srv.put())); s != DeviceStatus::ok) return s;
    t.width = width;
    t.height = height;
    return DeviceStatus::ok;
  }

  // T6.11: filtro de fondo (ver backdrop_passes.h) sobre `target`, leyendo de
  // él o, si below no es nulo, de `below` con la capa `layer` (target) encima.
  // Deja las figuras por enlazar. `shape` es el índice de su figura en el búfer
  // de instancias, con recorte de radio si `clipped`. Con `cut` (T6.17), la
  // figura va con la tijera ya puesta; las pasadas, a texturas de trabajo, no.
  DeviceStatus draw_backdrop(const Backdrop& b, const DrawList& list, std::uint32_t shape, bool clipped, bool cut, ID3D11RenderTargetView* target,
                             ID3D11RenderTargetView* below, ID3D11ShaderResourceView* layer) {
    auto* ctx = context_.get();
    const BackdropPasses passes = make_passes(b, int(list.width), int(list.height));
    const auto& r = passes.read;
    if (auto s = ensure_work(snapshot_, r.r - r.l, r.b - r.t, DXGI_FORMAT_B8G8R8A8_UNORM); s != DeviceStatus::ok) return s;
    for (std::size_t k = 0; k < std::min<std::size_t>(2, passes.passes.size()); ++k)
      if (auto s = ensure_work(work_[k], passes.width, passes.height, DXGI_FORMAT_R16G16B16A16_UNORM); s != DeviceStatus::ok) return s;
    ID3D11RenderTargetView* unbound = nullptr;
    ID3D11ShaderResourceView* none = nullptr;
    ctx->OMSetRenderTargets(1, &unbound, nullptr);
    {
      Com<ID3D11Resource> from;
      (below ? below : target)->GetResource(from.put());
      const D3D11_BOX box{UINT(r.l), UINT(r.t), 0, UINT(r.r), UINT(r.b), 1};
      ctx->CopySubresourceRegion(snapshot_.surface.texture.get(), 0, 0, 0, 0, from.get(), 0, &box);
    }
    ID3D11Buffer* cb = backdrop_constants_.get();
    ctx->PSSetConstantBuffers(1, 1, &cb);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(composite_vs_.get(), nullptr, 0);
    const auto run = [&](ID3D11PixelShader* ps, const BackdropConstants& c, ID3D11ShaderResourceView* from, ID3D11RenderTargetView* to, int w, int h) {
      const D3D11_VIEWPORT viewport{0, 0, float(w), float(h), 0, 1};
      ctx->PSSetShaderResources(0, 1, &none);
      ctx->OMSetRenderTargets(1, &to, nullptr);
      ctx->PSSetShaderResources(0, 1, &from);
      ctx->RSSetViewports(1, &viewport);
      ctx->UpdateSubresource(backdrop_constants_.get(), 0, nullptr, &c, 0, 0);
      ctx->PSSetShader(ps, nullptr, 0);
      ctx->Draw(3, 0);
    };
    if (cut) ctx->RSSetState(rasterizer_.get());
    if (below) run(backdrop_over_ps_.get(), passes.over, layer, snapshot_.surface.rtv.get(), r.r - r.l, r.b - r.t);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
    ID3D11ShaderResourceView* from = snapshot_.surface.srv.get();
    std::size_t next = 0;
    for (const auto& p : passes.passes) {
      run(backdrop_pass_ps_[int(p.kind)].get(), p.constants, from, work_[next].surface.rtv.get(), p.width, p.height);
      from = work_[next].surface.srv.get();
      next ^= 1;
    }
    ctx->PSSetShaderResources(0, 1, &none);
    ctx->OMSetRenderTargets(1, &target, nullptr);
    ctx->PSSetShaderResources(0, 1, &from);
    const D3D11_VIEWPORT viewport{0, 0, float(list.width), float(list.height), 0, 1};
    ctx->RSSetViewports(1, &viewport);
    ctx->UpdateSubresource(backdrop_constants_.get(), 0, nullptr, &passes.last, 0, 0);
    if (cut) ctx->RSSetState(scissor_rasterizer_.get());
    ctx->OMSetBlendState(backdrop_blend_.get(), nullptr, 0xffffffffu);
    bind_shapes();
    ctx->PSSetShader((clipped ? backdrop_shape_clip_ps_ : backdrop_shape_ps_).get(), nullptr, 0);
    ctx->DrawInstanced(4, 1, 0, shape);
    ctx->PSSetShaderResources(0, 1, &none);
    ctx->OMSetBlendState(blend_.get(), nullptr, 0xffffffffu);
    return DeviceStatus::ok;
  }

  // Capas: una textura por nivel de anidamiento, del tamaño del destino, que se
  // reutilizan entre cuadros.
  DeviceStatus ensure_layers(std::uint32_t w, std::uint32_t h, std::uint32_t depth) {
    if (layer_width_ != w || layer_height_ != h) {
      layers_.clear();
      layer_width_ = w;
      layer_height_ = h;
    }
    while (layers_.size() < depth) {
      Surface s;
      if (auto st = create_surface(w, h, true, s); st != DeviceStatus::ok) return st;
      layers_.push_back(std::move(s));
    }
    return DeviceStatus::ok;
  }

  // Sube las figuras del cuadro al búfer de instancias (crece por potencias de dos).
  DeviceStatus upload(const std::vector<ShapeInstance>& shapes) {
    const std::size_t n = shapes.size();
    if (!n) return DeviceStatus::ok;
    if (n > instance_capacity_) {
      std::size_t capacity = 256;
      while (capacity < n) capacity *= 2;
      if (capacity * sizeof(ShapeInstance) > D3D11_REQ_RESOURCE_SIZE_IN_MEGABYTES_EXPRESSION_A_TERM * 1024ull * 1024ull) return DeviceStatus::out_of_memory;
      D3D11_BUFFER_DESC d{};
      d.ByteWidth = UINT(capacity * sizeof(ShapeInstance));
      d.Usage = D3D11_USAGE_DYNAMIC;
      d.BindFlags = D3D11_BIND_VERTEX_BUFFER;
      d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
      instances_.reset();
      if (auto s = check(device_->CreateBuffer(&d, nullptr, instances_.put())); s != DeviceStatus::ok) {
        instance_capacity_ = 0;
        return s;
      }
      instance_capacity_ = capacity;
    }
    D3D11_MAPPED_SUBRESOURCE m{};
    if (auto s = check(context_->Map(instances_.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m)); s != DeviceStatus::ok) return s;
    std::memcpy(m.pData, shapes.data(), n * sizeof(ShapeInstance));
    context_->Unmap(instances_.get(), 0);
    return DeviceStatus::ok;
  }

  // Sube DrawList::data a la textura de datos (data_width texels de 4 float
  // por fila). Se recrea cuando hacen falta más filas; siempre hay una, para
  // que el shader tenga algo enlazado aunque el cuadro no traiga datos.
  DeviceStatus upload_data(const DrawList& list) {
    const std::size_t texels = list.data_texels();
    const std::size_t rows = std::max<std::size_t>(1, (texels + data_width - 1) / data_width);
    if (rows > data_rows_) {
      std::size_t capacity = 1;
      while (capacity < rows) capacity *= 2;
      D3D11_TEXTURE2D_DESC d{};
      d.Width = data_width;
      d.Height = UINT(capacity);
      d.MipLevels = 1;
      d.ArraySize = 1;
      d.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
      d.SampleDesc.Count = 1;
      d.Usage = D3D11_USAGE_DYNAMIC;
      d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
      data_srv_.reset();
      data_.reset();
      data_rows_ = 0;
      if (auto s = check(device_->CreateTexture2D(&d, nullptr, data_.put())); s != DeviceStatus::ok) return s;
      if (auto s = check(device_->CreateShaderResourceView(data_.get(), nullptr, data_srv_.put())); s != DeviceStatus::ok) return s;
      data_rows_ = capacity;
    }
    if (!texels) return DeviceStatus::ok;
    D3D11_MAPPED_SUBRESOURCE m{};
    if (auto s = check(context_->Map(data_.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m)); s != DeviceStatus::ok) return s;
    for (std::size_t row = 0; row * data_width < texels; ++row) {
      const std::size_t n = std::min<std::size_t>(data_width, texels - row * data_width);
      std::memcpy(static_cast<std::uint8_t*>(m.pData) + row * m.RowPitch, list.data.data() + row * data_width * 4, n * 4 * sizeof(float));
    }
    context_->Unmap(data_.get(), 0);
    return DeviceStatus::ok;
  }

  // T6.5: textura del atlas de glifos, R8_UNORM de atlas_page_size² por
  // página y atlas_max_pages capas, que dura entre cuadros como el GlyphAtlas
  // del codificador; cada lista trae solo los rectángulos nuevos.
  DeviceStatus upload_atlas(const DrawList& list) {
    if (!list.atlas.follows(atlas_state_)) return DeviceStatus::invalid;
    for (const auto& u : list.atlas_uploads)
      if (u.page >= atlas_max_pages || u.width == 0 || u.height == 0 || u.width > atlas_page_size || u.height > atlas_page_size ||
          u.x > atlas_page_size - u.width || u.y > atlas_page_size - u.height || u.bytes.size() != std::size_t(u.width) * u.height)
        return DeviceStatus::invalid;
    if (!atlas_) {
      D3D11_TEXTURE2D_DESC d{};
      d.Width = atlas_page_size;
      d.Height = atlas_page_size;
      d.MipLevels = 1;
      d.ArraySize = atlas_max_pages;
      d.Format = DXGI_FORMAT_R8_UNORM;
      d.SampleDesc.Count = 1;
      d.Usage = D3D11_USAGE_DEFAULT;
      d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      if (auto s = check(device_->CreateTexture2D(&d, nullptr, atlas_.put())); s != DeviceStatus::ok) return s;
      if (auto s = check(device_->CreateShaderResourceView(atlas_.get(), nullptr, atlas_srv_.put())); s != DeviceStatus::ok) {
        atlas_.reset();
        return s;
      }
    }
    if (list.atlas.id != 0) atlas_state_ = list.atlas;
    for (const auto& u : list.atlas_uploads) {
      const D3D11_BOX box{u.x, u.y, 0, u.x + u.width, u.y + u.height, 1};
      context_->UpdateSubresource(atlas_.get(), D3D11CalcSubresource(0, u.page, 1), &box, u.bytes.data(), u.width, 0);
    }
    return DeviceStatus::ok;
  }

  // T6.8: textura del atlas de imágenes, R8G8B8A8_UNORM con los bytes B, G,
  // R, A de cada imagen tal cual (el shader los lee en ese orden), de
  // image_page_size² por página e image_max_pages capas. Se crea con la
  // primera lista que usa imágenes y dura entre cuadros como el ImageAtlas.
  DeviceStatus upload_images(const DrawList& list) {
    if (!list.images.follows(images_state_)) return DeviceStatus::invalid;
    for (const auto& u : list.image_uploads)
      if (u.page >= image_max_pages || u.width == 0 || u.height == 0 || u.width > image_page_size || u.height > image_page_size ||
          u.x > image_page_size - u.width || u.y > image_page_size - u.height || u.bytes.size() != std::size_t(u.width) * u.height * 4)
        return DeviceStatus::invalid;
    if (!images_ && (list.images.id != 0 || !list.image_uploads.empty())) {
      D3D11_TEXTURE2D_DESC d{};
      d.Width = image_page_size;
      d.Height = image_page_size;
      d.MipLevels = 1;
      d.ArraySize = image_max_pages;
      d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      d.SampleDesc.Count = 1;
      d.Usage = D3D11_USAGE_DEFAULT;
      d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      if (auto s = check(device_->CreateTexture2D(&d, nullptr, images_.put())); s != DeviceStatus::ok) return s;
      if (auto s = check(device_->CreateShaderResourceView(images_.get(), nullptr, images_srv_.put())); s != DeviceStatus::ok) {
        images_.reset();
        return s;
      }
    }
    if (list.images.id != 0) images_state_ = list.images;
    for (const auto& u : list.image_uploads) {
      const D3D11_BOX box{u.x, u.y, 0, u.x + u.width, u.y + u.height, 1};
      context_->UpdateSubresource(images_.get(), D3D11CalcSubresource(0, u.page, 1), &box, u.bytes.data(), u.width * 4, 0);
    }
    return DeviceStatus::ok;
  }

  void bind_shapes() {
    auto* ctx = context_.get();
    ctx->IASetInputLayout(input_layout_.get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11Buffer* vb = instances_.get();
    const UINT stride = sizeof(ShapeInstance), offset = 0;
    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx->VSSetShader(shape_vs_.get(), nullptr, 0);
    ctx->PSSetShader(shape_ps_.get(), nullptr, 0);
    ID3D11ShaderResourceView* views[3] = {data_srv_.get(), atlas_srv_.get(), images_srv_.get()};
    ctx->PSSetShaderResources(1, 3, views);
  }

  Com<ID3D11Device> device_;
  Com<ID3D11DeviceContext> context_;
  Com<IDXGIFactory> factory_;

  // ---- Medida de GPU -------------------------------------------------------
  // Un anillo de cuadros: en cada uno, una consulta TIMESTAMP_DISJOINT y una
  // marca de tiempo al empezar y tras cada tanda de dibujo, con el tipo de
  // shader de la tanda. Se leen con DONOTFLUSH, sin esperar a la GPU; si la
  // ranura del cuadro aún no se pudo leer, ese cuadro no se mide.
  struct TimingSlot {
    Com<ID3D11Query> disjoint;
    std::vector<Com<ID3D11Query>> stamps;
    std::vector<int> kinds;  // tipo de la tanda que termina en cada marca (la primera, -1)
    std::size_t used{};
    std::uint64_t frame{};
    bool pending{};
  };
  static constexpr std::size_t timing_ring = 6, timing_max_stamps = 1024;
  bool timing_on_{}, timing_detail_{};
  std::uint32_t skip_kinds_{};
  TimingSlot timing_slots_[timing_ring];
  std::uint64_t timing_frame_{};
  GpuTiming last_timing_{};
  bool have_timing_{};

  bool query(D3D11_QUERY kind, Com<ID3D11Query>& q) {
    if (q) return true;
    D3D11_QUERY_DESC d{kind, 0};
    return SUCCEEDED(device_->CreateQuery(&d, q.put()));
  }

  TimingSlot* begin_timing() {
    if (!timing_on_) return nullptr;
    collect_timing();
    TimingSlot& s = timing_slots_[timing_frame_ % timing_ring];
    if (s.pending || !query(D3D11_QUERY_TIMESTAMP_DISJOINT, s.disjoint)) {
      ++timing_frame_;
      return nullptr;
    }
    s.used = 0;
    s.kinds.clear();
    s.frame = timing_frame_++;
    context_->Begin(s.disjoint.get());
    stamp(&s, -1);
    return &s;
  }

  void stamp(TimingSlot* s, int kind) {
    if (!s || s->used >= timing_max_stamps) return;
    if (s->stamps.size() <= s->used) s->stamps.resize(s->used + 1);
    if (!query(D3D11_QUERY_TIMESTAMP, s->stamps[s->used])) return;
    context_->End(s->stamps[s->used].get());
    s->kinds.push_back(kind);
    ++s->used;
  }

  void end_timing(TimingSlot* s) {
    if (!s) return;
    stamp(s, gpu_timing_kinds - 1);
    context_->End(s->disjoint.get());
    s->pending = true;
  }

  // Lee, sin esperar, las ranuras ya terminadas; se queda con la más nueva.
  void collect_timing() {
    for (auto& s : timing_slots_) {
      if (!s.pending) continue;
      D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
      if (context_->GetData(s.disjoint.get(), &dj, sizeof dj, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
      std::vector<UINT64> t(s.used);
      bool ready = true;
      for (std::size_t i = 0; i < s.used && ready; ++i)
        ready = context_->GetData(s.stamps[i].get(), &t[i], sizeof t[i], D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK;
      if (!ready) continue;
      s.pending = false;
      if (dj.Disjoint || dj.Frequency == 0 || s.used < 2) continue;
      GpuTiming g;
      g.frame = s.frame;
      const double to_ms = 1000.0 / double(dj.Frequency);
      g.total_ms = double(t[s.used - 1] - t[0]) * to_ms;
      for (std::size_t i = 1; i < s.used; ++i)
        if (s.kinds[i] >= 0 && s.kinds[i] < gpu_timing_kinds) g.kind_ms[s.kinds[i]] += double(t[i] - t[i - 1]) * to_ms;
      if (!have_timing_ || g.frame > last_timing_.frame) last_timing_ = g;
      have_timing_ = true;
    }
  }
  Com<ID3D11InfoQueue> info_queue_;
  Com<ID3D11VertexShader> shape_vs_, composite_vs_;
  Com<ID3D11PixelShader> shape_ps_, border_ps_, border_arc_ps_, composite_ps_;
  Com<ID3D11PixelShader> shape_clip_ps_, border_clip_ps_, border_arc_clip_ps_;
  Com<ID3D11PixelShader> glyph_ps_, glyph_clip_ps_, gradient_ps_, gradient_clip_ps_, shadow_ps_, shadow_clip_ps_;
  Com<ID3D11PixelShader> image_ps_, image_clip_ps_;
  Com<ID3D11PixelShader> backdrop_over_ps_, backdrop_pass_ps_[4], backdrop_shape_ps_, backdrop_shape_clip_ps_;
  Com<ID3D11Buffer> backdrop_constants_;
  Com<ID3D11BlendState> backdrop_blend_;
  Work snapshot_, work_[2];
  Com<ID3D11Texture2D> atlas_;
  Com<ID3D11ShaderResourceView> atlas_srv_;
  AtlasState atlas_state_{};
  Com<ID3D11Texture2D> images_;
  Com<ID3D11ShaderResourceView> images_srv_;
  AtlasState images_state_{};
  Com<ID3D11InputLayout> input_layout_;
  Com<ID3D11Buffer> constants_, instances_;
  Com<ID3D11Texture2D> data_;
  Com<ID3D11ShaderResourceView> data_srv_;
  std::size_t data_rows_{};
  Com<ID3D11BlendState> blend_;
  Com<ID3D11RasterizerState> rasterizer_, scissor_rasterizer_;
  Com<ID3D11DeviceContext1> context1_;  // solo si admite ClearView
  std::vector<D3D11_RECT> clear_rects_;
  std::vector<std::uint8_t> zeros_;
  std::size_t instance_capacity_{};
  std::vector<Surface> layers_;
  std::uint32_t layer_width_{}, layer_height_{};
  DeviceInfo info_;
};

DeviceStatus D3D11Offscreen::read_pixels(std::vector<std::uint8_t>& bgra) {
  return device_.read_texture(surface.texture.get(), staging.get(), width_, height_, bgra);
}

DeviceStatus D3D11Swapchain::bind_back_buffer() {
  Com<ID3D11Texture2D> back;
  if (auto s = device_.check(chain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(back.put()))); s != DeviceStatus::ok) return s;
  return device_.check(device_.device()->CreateRenderTargetView(back.get(), nullptr, rtv.put()));
}

DeviceStatus D3D11Swapchain::resize(std::uint32_t w, std::uint32_t h) {
  if (w == 0 || h == 0) return DeviceStatus::invalid;  // ventana minimizada: quien llama no pinta
  if (w == width_ && h == height_) return DeviceStatus::ok;
  presents_ = 0;  // los búferes nuevos no guardan nada
  shown_ = false;
  // El búfer trasero no puede tener referencias vivas al redimensionar.
  rtv.reset();
  device_.context()->OMSetRenderTargets(0, nullptr, nullptr);
  device_.context()->Flush();
  if (auto s = device_.check(chain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, tearing ? UINT(DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) : 0u)); s != DeviceStatus::ok) return s;
  width_ = w;
  height_ = h;
  return bind_back_buffer();
}

DeviceStatus D3D11Swapchain::present(PresentMode mode) {
  // ALLOW_TEARING solo con intervalo 0 (y nunca en pantalla completa exclusiva,
  // que esta cadena no usa).
  const bool vsync = mode == PresentMode::vsync;
  return after_present(chain->Present(vsync ? 1 : 0, !vsync && tearing ? UINT(DXGI_PRESENT_ALLOW_TEARING) : 0u));
}

DeviceStatus D3D11Swapchain::present_region(PresentMode mode, const PaintRegion& changed) {
  // Los rectángulos se miden contra el cuadro que se ve: la primera
  // presentación de una cadena, o tras una que no se mostró, va entera.
  if (!preserved || !chain1 || !dirty_rects_ || !shown_ || changed.full || changed.count == 0) return present(mode);
  RECT rects[software::damage::max_boxes];
  for (int i = 0; i < changed.count; ++i) rects[i] = {changed.boxes[i].l, changed.boxes[i].t, changed.boxes[i].r, changed.boxes[i].b};
  DXGI_PRESENT_PARAMETERS parameters{};
  parameters.DirtyRectsCount = UINT(changed.count);
  parameters.pDirtyRects = rects;
  const bool vsync = mode == PresentMode::vsync;
  const HRESULT hr = chain1->Present1(vsync ? 1 : 0, !vsync && tearing ? UINT(DXGI_PRESENT_ALLOW_TEARING) : 0u, &parameters);
  if (hr == DXGI_ERROR_INVALID_CALL || hr == E_INVALIDARG) {
    // Este sistema no los admite así: no se presentó nada; se presenta entero.
    dirty_rects_ = false;
    return present(mode);
  }
  return after_present(hr);
}

DeviceStatus D3D11Swapchain::after_present(HRESULT hr) {
  if (hr == DXGI_STATUS_OCCLUDED) {
    // Ventana tapada o minimizada: nada que mostrar. No se sabe si los
    // búferes giraron, así que lo que guardan deja de valer.
    presents_ = 0;
    shown_ = false;
    return DeviceStatus::ok;
  }
  // Con flip, Direct3D 11 rota los búferes por debajo: el 0 sigue siendo el
  // trasero y la vista de destino sigue valiendo.
  if (SUCCEEDED(hr)) {
    presents_ = std::min(presents_ + 1, buffers);
    shown_ = true;
  }
  return device_.check(hr);
}

DeviceStatus D3D11Swapchain::read_back_buffer(std::vector<std::uint8_t>& bgra) {
  Com<ID3D11Texture2D> back, staging;
  if (auto s = device_.check(chain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(back.put()))); s != DeviceStatus::ok) return s;
  D3D11_TEXTURE2D_DESC d{};
  d.Width = width_;
  d.Height = height_;
  d.MipLevels = d.ArraySize = 1;
  d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  d.SampleDesc.Count = 1;
  d.Usage = D3D11_USAGE_STAGING;
  d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  if (auto s = device_.check(device_.device()->CreateTexture2D(&d, nullptr, staging.put())); s != DeviceStatus::ok) return s;
  return device_.read_texture(back.get(), staging.get(), width_, height_, bgra);
}

}  // namespace

std::unique_ptr<Device> create_device(const Options& options, DeviceStatus& status) {
  auto device = std::make_unique<D3D11Device>();
  status = device->create(options);
  if (status != DeviceStatus::ok) return nullptr;
  return device;
}

bool environment_flag(const char* name) noexcept {
  char value[8]{};
  const DWORD n = GetEnvironmentVariableA(name, value, DWORD(sizeof value));
  return n >= sizeof value || (n > 0 && !(value[0] == '0' && value[1] == 0));
}

std::vector<std::string> debug_messages(Device& device) {
  if (auto* d = dynamic_cast<D3D11Device*>(&device)) return d->take_messages();
  return {};
}

}  // namespace aether::rendering::gpu::d3d11
