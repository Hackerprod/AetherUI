#pragma once
// Cache, entre cuadros, de las integrales de borde de las sombras por eje.
//
// Las integrales de una sombra (16 erfc por pixel de borde) dependen solo de la
// geometria del eje y del desenfoque. Una escena quieta repite cada cuadro las
// mismas, con los mismos dobles. La clave es esa geometria bit a bit, asi que un
// acierto da exactamente los valores que se volverian a calcular.
//
// Solo la usa la ruta por tramos; el oraculo calcula siempre. Vive en el
// FrameStore de la superficie (un hilo), hasta que exista el gestor de recursos
// de T1.6. Presupuesto fijo: si una entrada nueva no cabe, no se guarda y el
// cuadro calcula como antes. Al empezar un cuadro se desalojan las entradas que
// el cuadro anterior no uso.
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>
#include "../native_frame.h"
#if defined(_MSC_VER)
#define AETHER_SHADOW_CACHE_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define AETHER_SHADOW_CACHE_NOINLINE __attribute__((noinline))
#else
#define AETHER_SHADOW_CACHE_NOINLINE
#endif
namespace aether::rendering::software {
struct ShadowAxisKey {
 int first{},last{};
 double low{},high{},a{},b{},el{},eh{},sigma{};
 bool operator==(const ShadowAxisKey& o) const noexcept {
  return first==o.first&&last==o.last&&std::memcmp(&low,&o.low,7*sizeof(double))==0;
 }
};
struct ShadowAxisKeyHash {
 std::size_t operator()(const ShadowAxisKey& k) const noexcept {
  std::uint64_t h=1469598103934665603ull;
  const auto mix=[&](std::uint64_t v){h^=v;h*=1099511628211ull;h^=h>>29;};
  mix(std::uint64_t(std::uint32_t(k.first))|std::uint64_t(std::uint32_t(k.last))<<32);
  const double* d=&k.low;
  for(int i=0;i<7;++i){std::uint64_t v;std::memcpy(&v,d+i,8);mix(v);}
  return std::size_t(h);
 }
};
class ShadowAxisCache final : public RasterCacheSlot {
public:
 // Bytes de valores guardados como maximo (dos dobles por pixel del eje).
 static constexpr std::size_t budget_bytes=4u<<20;
 // Fuera de linea: es codigo frio y no debe engordar el nucleo de pintado.
 AETHER_SHADOW_CACHE_NOINLINE void begin_frame() noexcept {
  ++frame_;
  for(auto it=entries_.begin();it!=entries_.end();) {
   if(it->second.used+1<frame_){bytes_-=it->second.values.size()*sizeof(double);it=entries_.erase(it);}
   else ++it;
  }
 }
 // Valores (total y excluida, n cada uno) si la clave esta guardada.
 AETHER_SHADOW_CACHE_NOINLINE const double* find(const ShadowAxisKey& k) noexcept {
  const auto it=entries_.find(k);
  if(it==entries_.end())return nullptr;
  it->second.used=frame_;++hits_;
  return it->second.values.data();
 }
 // Guarda n totales y n partes excluidas, en ese orden.
 AETHER_SHADOW_CACHE_NOINLINE void store(const ShadowAxisKey& k,const double* values,const double* excluded,std::size_t n) noexcept {
  const std::size_t add=2*n*sizeof(double);
  if(bytes_+add>budget_bytes)return;
  try {
   Entry e;e.used=frame_;e.values.resize(2*n);
   if(n){std::memcpy(e.values.data(),values,n*sizeof(double));std::memcpy(e.values.data()+n,excluded,n*sizeof(double));}
   if(entries_.emplace(k,std::move(e)).second)bytes_+=add;
  } catch(...) {}
 }
 std::size_t bytes() const noexcept {return bytes_;}
 std::size_t entries() const noexcept {return entries_.size();}
 std::uint64_t hits() const noexcept {return hits_;}
private:
 struct Entry {std::uint64_t used{};std::vector<double> values;};
 std::unordered_map<ShadowAxisKey,Entry,ShadowAxisKeyHash> entries_;
 std::size_t bytes_{};
 std::uint64_t frame_{},hits_{};
};
// La cache de la superficie, creada la primera vez, o nula si no se pudo crear.
// Empieza el cuadro (desaloja lo que el cuadro anterior no uso).
AETHER_SHADOW_CACHE_NOINLINE inline ShadowAxisCache* begin_shadow_cache(FrameStore& store) noexcept {
 if(!store.raster_cache(CacheSlot::shadow_axes)) {
  try {store.set_raster_cache(CacheSlot::shadow_axes,std::make_unique<ShadowAxisCache>());} catch(...) {}
 }
 auto* cache=dynamic_cast<ShadowAxisCache*>(store.raster_cache(CacheSlot::shadow_axes));
 if(cache)cache->begin_frame();
 return cache;
}
}
