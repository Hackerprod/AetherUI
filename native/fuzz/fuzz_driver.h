// T3.9: arnes comun de los objetivos de fuzzing del lector de fuentes.
//
// Con libFuzzer (clang, -DAETHER_LIBFUZZER y -fsanitize=fuzzer) cada objetivo
// solo exporta LLVMFuzzerTestOneInput. Sin libFuzzer (gcc, MSVC, la bateria de
// ctest) este archivo da un main que repite el corpus y despues aplica
// mutaciones deterministas a cada semilla: es la ejecucion corta de CI y no
// necesita ninguna biblioteca de fuzzing.
//
//   objetivo <archivo o carpeta>... [--mutaciones=N] [--semilla=S]
//
// Un fallo de verdad es una lectura fuera de limites (ASan), un comportamiento
// indefinido (UBSan) o una excepcion que escapa; los objetivos solo dejan
// pasar std::bad_alloc, que no es un error del lector.
#pragma once
#include <cstddef>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,std::size_t size);

// Invariante rota: detener el proceso como un fallo. __builtin_trap solo existe
// en GCC y Clang; MSVC no lo tiene, asi que alli se usa std::abort.
#if defined(_MSC_VER) && !defined(__clang__)
#include <cstdlib>
#define AETHER_FUZZ_TRAP() std::abort()
#else
#define AETHER_FUZZ_TRAP() __builtin_trap()
#endif

#ifndef AETHER_LIBFUZZER
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace aether_fuzz {
// splitmix64: la misma secuencia en cualquier plataforma.
struct Rng {
 std::uint64_t s;
 std::uint64_t next() noexcept {std::uint64_t z=(s+=0x9e3779b97f4a7c15ull);z=(z^(z>>30))*0xbf58476d1ce4e5b9ull;z=(z^(z>>27))*0x94d049bb133111ebull;return z^(z>>31);}
 std::size_t below(std::size_t n) noexcept {return n?std::size_t(next()%n):0;}
};
// Mutaciones pensadas para un archivo TrueType: casi todo el dano interesante
// esta en las cabeceras (directorio, head, hhea, maxp, loca, cmap) y en los
// campos de 16 y 32 bits, asi que se tocan sobre todo los primeros bytes y
// valores frontera, ademas de recortes y bloques repetidos.
inline void mutate(std::vector<std::uint8_t>& b,Rng& r) {
 if(b.empty()){b.push_back(std::uint8_t(r.next()));return;}
 const unsigned edits=1+unsigned(r.below(4));
 for(unsigned e=0;e<edits&&!b.empty();++e){
  const std::size_t head=std::min<std::size_t>(b.size(),r.below(2)?512:b.size());
  const std::size_t at=r.below(head);
  switch(r.below(7)){
   case 0: b[at]^=std::uint8_t(1u<<r.below(8));break;
   case 1: b[at]=std::uint8_t(r.next());break;
   case 2: {static const std::uint16_t edge[]={0,1,0x7fff,0x8000,0xffff,0xfffe,16,64,256};
            const auto v=edge[r.below(sizeof edge/sizeof edge[0])];if(at+1<b.size()){b[at]=std::uint8_t(v>>8);b[at+1]=std::uint8_t(v);}break;}
   case 3: {static const std::uint32_t edge[]={0,0xffffffffu,0x7fffffffu,0x80000000u,0x10000u};
            const auto v=edge[r.below(sizeof edge/sizeof edge[0])];for(int k=0;k<4&&at+k<b.size();++k)b[at+k]=std::uint8_t(v>>(24-8*k));break;}
   case 4: b.resize(r.below(b.size())+1);break;
   case 5: {const std::size_t n=1+r.below(std::min<std::size_t>(64,b.size()-at));const std::size_t to=r.below(b.size());
            for(std::size_t k=0;k<n&&to+k<b.size();++k){b[to+k]=b[at+k];}
            break;}
   default: {const std::int32_t d=std::int32_t(r.below(5))-2;if(at+1<b.size()){const int v=(b[at]<<8|b[at+1])+d;b[at]=std::uint8_t(v>>8);b[at+1]=std::uint8_t(v);}break;}
  }
 }
}
inline std::vector<std::uint8_t> slurp(const std::filesystem::path& p) {
 std::ifstream in(p,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};
}
}

int main(int argc,char** argv) {
 std::size_t mutations=200;std::uint64_t seed=1;std::vector<std::filesystem::path> inputs;
 for(int i=1;i<argc;++i){
  const std::string a=argv[i];
  if(a.rfind("--mutaciones=",0)==0)mutations=std::strtoull(a.c_str()+13,nullptr,10);
  else if(a.rfind("--semilla=",0)==0)seed=std::strtoull(a.c_str()+10,nullptr,10);
  else if(std::filesystem::is_directory(a)){for(const auto& e:std::filesystem::directory_iterator(a))if(e.is_regular_file())inputs.push_back(e.path());}
  else inputs.push_back(a);
 }
 std::sort(inputs.begin(),inputs.end());
 if(inputs.empty()){std::fprintf(stderr,"uso: %s <archivo o carpeta>... [--mutaciones=N] [--semilla=S]\n",argv[0]);return 2;}
 std::size_t runs=0;
 for(const auto& p:inputs){
  const auto bytes=aether_fuzz::slurp(p);
  LLVMFuzzerTestOneInput(bytes.data(),bytes.size());++runs;
  std::uint64_t h=1469598103934665603ull;for(const char c:p.filename().string())h=(h^std::uint8_t(c))*1099511628211ull;
  aether_fuzz::Rng r{seed^h};
  for(std::size_t m=0;m<mutations;++m){auto b=bytes;aether_fuzz::mutate(b,r);if(r.below(4)==0)aether_fuzz::mutate(b,r);LLVMFuzzerTestOneInput(b.data(),b.size());++runs;}
 }
 std::printf("%s: %zu ejecuciones sin fallo (%zu semillas)\n",argv[0],runs,inputs.size());
 return 0;
}
#endif
