#pragma once
// Conjunto de punteros con direccionamiento abierto que conserva su memoria
// entre cuadros (T2.3). Sustituye a std::unordered_set para decidir que
// mascaras de glifo ya se han anadido a un cuadro: aquel reserva un nodo por
// insercion; este solo reserva al crecer y despues reutiliza su tabla.
// No admite nullptr (es la marca de casilla vacia).
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aether::rendering::general {

class PointerSet final {
public:
 // Vacia el conjunto sin liberar la tabla.
 void reset() noexcept {
  if(count_)for(auto& s:slots_)s=nullptr;
  count_=0;
 }
 // true si `p` no estaba y se ha anadido; false si ya estaba o es nullptr.
 bool insert(const void* p) {
  if(!p)return false;
  if((count_+1)*2>slots_.size())grow();
  const std::size_t mask=slots_.size()-1;
  for(std::size_t h=hash(p)&mask;;h=(h+1)&mask) {
   if(!slots_[h]){slots_[h]=p;++count_;return true;}
   if(slots_[h]==p)return false;
  }
 }
 bool contains(const void* p) const noexcept {
  if(!p||slots_.empty())return false;
  const std::size_t mask=slots_.size()-1;
  for(std::size_t h=hash(p)&mask;;h=(h+1)&mask) {
   if(!slots_[h])return false;
   if(slots_[h]==p)return true;
  }
 }
 std::size_t size() const noexcept { return count_; }
 std::size_t capacity() const noexcept { return slots_.size(); }
private:
 static std::size_t hash(const void* p) noexcept {
  auto x=std::uint64_t(reinterpret_cast<std::uintptr_t>(p));
  x^=x>>33;x*=0xff51afd7ed558ccdULL;x^=x>>33;
  return std::size_t(x);
 }
 void grow() {
  std::vector<const void*> old(slots_.size()<64?64:slots_.size()*2,nullptr);
  old.swap(slots_);
  count_=0;
  for(const void* p:old)if(p)insert(p);
 }
 std::vector<const void*> slots_; // tamano potencia de dos, carga <= 1/2
 std::size_t count_{};
};

} // namespace aether::rendering::general
