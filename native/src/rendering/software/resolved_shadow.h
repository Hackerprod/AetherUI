#pragma once
// Modo sombra de T1.2 (opcion de CMake AETHER_RESOLVED_SHADOW, apagada por
// defecto). Cada cuadro que pasa por el nucleo, venga de la lista general o
// de la ruta HTML directa, se traduce tambien al cuadro resuelto y se valida.
// No cambia lo que se pinta. Si el nucleo acepta un cuadro que el resolvedor
// no sabe expresar o que no valida, el proceso aborta con el motivo: es un
// defecto del formato o del resolvedor.
//
// Los cuadros de un tipo que el resolvedor todavia no lee (el cuadro propio
// de la ruta HTML directa, InteractionPreparedFrame) se cuentan aparte.
#include "software_renderer.h"
#include "../resolved/resolve.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <type_traits>
namespace aether::rendering::software::resolved_shadow {
struct Totals {
 std::atomic<std::uint64_t> frames{},accepted{},unresolved{},invalid{},unread{},operations{},bytes{},glyphs{};
 ~Totals() {
  if(frames.load()||unread.load()) std::fprintf(stderr,"resolved-shadow: cuadros=%llu aceptados=%llu no_resueltos=%llu no_validos=%llu sin_lector=%llu operaciones=%llu glifos=%llu bytes=%llu\n",
   (unsigned long long)frames.load(),(unsigned long long)accepted.load(),(unsigned long long)unresolved.load(),(unsigned long long)invalid.load(),
   (unsigned long long)unread.load(),(unsigned long long)operations.load(),(unsigned long long)glyphs.load(),(unsigned long long)bytes.load());
 }
};
inline Totals& totals() noexcept { static Totals t; return t; }
template<class Store,class Frame> void check(Store& store,const Frame& frame,const Result& result) noexcept {
 auto& t=totals();
 try {
  Viewport v;
  if(store.current_viewport(v)!=FrameStatus::ok||!v.width||!v.height) return;
  if constexpr(!std::is_same_v<Frame,preparation::PreparedFrame>) { (void)frame;(void)result;++t.unread;return; }
  else {
   ++t.frames;
   const bool ok=result.status==Status::ok;
   if(ok) ++t.accepted;
   const auto resolved=resolved::resolve(frame,std::uint32_t(v.width),std::uint32_t(v.height),double(v.dpi));
   if(const auto* failure=std::get_if<resolved::ResolveFailure>(&resolved)) {
    ++t.unresolved;
    if(ok) { std::fprintf(stderr,"resolved-shadow: el nucleo acepta un cuadro que no se resuelve (codigo %d, evento %zu)\n",int(failure->code),failure->source); std::abort(); }
    return;
   }
   const auto& f=std::get<resolved::Frame>(resolved);
   if(const auto issue=resolved::validate(f)) {
    ++t.invalid;
    if(ok) { std::fprintf(stderr,"resolved-shadow: cuadro aceptado que no valida (codigo %d en %s[%zu])\n",int(issue->code),issue->table,issue->index); std::abort(); }
    return;
   }
   if(ok) { t.operations+=f.operations.size(); t.glyphs+=f.glyphs.size(); t.bytes+=resolved::byte_size(f); }
  }
 } catch(...) {}
}
}
