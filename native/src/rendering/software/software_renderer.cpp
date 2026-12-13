#include "software_renderer.h"
#include "render_kernel.h"
#ifdef AETHER_RESOLVED_SHADOW
#include "../resolved/resolve.h"
#include <cstdio>
#include <cstdlib>
#endif
namespace aether::rendering::software {
#ifdef AETHER_RESOLVED_SHADOW
namespace {
// Modo sombra de T1.2 (opcion de CMake AETHER_RESOLVED_SHADOW, apagada por
// defecto): cada cuadro que entra al rasterizador se traduce tambien al cuadro
// resuelto y se valida. No cambia lo que se pinta. Si el rasterizador acepta un
// cuadro que el resolvedor no sabe expresar o que no valida, el proceso aborta
// con el motivo: es un defecto del formato o del resolvedor.
struct ShadowTotals {
 std::uint64_t frames{},accepted{},unresolved{},invalid{},operations{},bytes{},glyphs{};
 ~ShadowTotals() {
  if(frames) std::fprintf(stderr,"resolved-shadow: cuadros=%llu aceptados=%llu no_resueltos=%llu no_validos=%llu operaciones=%llu glifos=%llu bytes=%llu\n",
   (unsigned long long)frames,(unsigned long long)accepted,(unsigned long long)unresolved,(unsigned long long)invalid,
   (unsigned long long)operations,(unsigned long long)glyphs,(unsigned long long)bytes);
 }
};
void shadow_resolve(FrameStore& store,const prep::PreparedFrame& frame,const Result& result) noexcept {
 static ShadowTotals totals;
 try {
  Viewport v;
  if(store.current_viewport(v)!=FrameStatus::ok||!v.width||!v.height) return;
  ++totals.frames;
  const bool ok=result.status==Status::ok;
  if(ok) ++totals.accepted;
  const auto resolved=resolved::resolve(frame,std::uint32_t(v.width),std::uint32_t(v.height),double(v.dpi));
  if(const auto* failure=std::get_if<resolved::ResolveFailure>(&resolved)) {
   ++totals.unresolved;
   if(ok) { std::fprintf(stderr,"resolved-shadow: el rasterizador acepta un cuadro que no se resuelve (codigo %d, evento %zu)\n",int(failure->code),failure->source); std::abort(); }
   return;
  }
  const auto& f=std::get<resolved::Frame>(resolved);
  if(const auto issue=resolved::validate(f)) {
   ++totals.invalid;
   if(ok) { std::fprintf(stderr,"resolved-shadow: cuadro aceptado que no valida (codigo %d en %s[%zu])\n",int(issue->code),issue->table,issue->index); std::abort(); }
   return;
  }
  if(ok) { totals.operations+=f.operations.size(); totals.glyphs+=f.glyphs.size(); totals.bytes+=resolved::byte_size(f); }
 } catch(...) {}
}
}
#define AETHER_SHADOW(store,frame,call) do { const Result shadow_result=(call); shadow_resolve(store,frame,shadow_result); return shadow_result; } while(0)
#else
#define AETHER_SHADOW(store,frame,call) return (call)
#endif
namespace {
struct LegacyRenderStorage {
 using Store=FrameStore;using PreparedFrame=prep::PreparedFrame;using Mask=text::GlyphMaskA8;using Font=text::FontInstance;using Text=prep::Text;using Gradient=prep::LinearGradientFill;
 template<class T> auto vector()const{return std::vector<T>{};}
 template<class K,class V> auto map()const{return std::map<K,V>{};}
 template<class K> auto set()const{return std::set<K>{};}
 auto layers(std::size_t n)const{return std::vector<std::vector<std::uint8_t>>(n);}
 bool valid_mask(const Mask&)const noexcept{return true;}
 std::size_t mask_metadata()const noexcept{return sizeof(text::GlyphMaskA8)+256;}
 std::size_t font_bytes(const Font& f)const noexcept{return f.byte_view().size();}
 [[noreturn]] Result unexpected(std::size_t,std::uint64_t)const noexcept{std::terminate();}
};
}
Result render(FrameStore& store,const prep::PreparedFrame& frame,prep::Cancellation* cancel) noexcept {
 AETHER_SHADOW(store,frame,render_kernel::render_impl(LegacyRenderStorage{},store,frame,nullptr,cancel));
}
Result render_a8(FrameStore& store,const prep::PreparedFrame& frame,
 std::span<const std::shared_ptr<const text::GlyphMaskA8>> masks,prep::Cancellation* cancel) noexcept {
 // Ciclo 17 (K2, §1.3): la ruta de produccion usa FractionalRectA8Clip.
 // Neutra a geometria integral (byte-identica, test_interaction_owned_raster
 // :85-86) y exacta a geometria fraccionaria (:32, :87-93). render() (ruta
 // display-list, dpi 1) queda en IntegerA8Clip.
 AETHER_SHADOW(store,frame,render_kernel::render_impl<render_kernel::FractionalRectA8Clip>(LegacyRenderStorage{},store,frame,&masks,cancel));
}
namespace {
struct GeneralRenderStorage : LegacyRenderStorage {
 using general_text=void;
 bool reference{};
 bool reference_raster()const noexcept{return reference;}
};
}
Result render_general(FrameStore& store,const prep::PreparedFrame& frame,
 std::span<const std::shared_ptr<const text::GlyphMaskA8>> masks,prep::Cancellation* cancel,bool reference) noexcept {
 GeneralRenderStorage storage;storage.reference=reference;
 AETHER_SHADOW(store,frame,render_kernel::render_impl<render_kernel::FractionalRectA8Clip>(storage,store,frame,&masks,cancel));
}
}
