// hlslc: compila un shader del backend GPU a bytecode DXBC y lo escribe como
// cabecera C++ (T6.3). Programa de Windows: usa D3DCompile de
// d3dcompiler_47.dll, que trae Windows 10 y 11 (y Wine, con su compilador
// vkd3d). El backend nunca compila en tiempo de ejecución: las cabeceras se
// generan con este programa y se guardan en el repositorio
// (gpu/shaders/compiled/); la prueba gpu_shader_sources comprueba en Linux que
// corresponden a la fuente actual.
//
// Uso: hlslc <fuente.hlsl> <entrada> <perfil> <nombre> <salida.h>
//
// La cabecera lleva, por cada archivo leído (la fuente y sus #include), una
// línea "// aether-hlsl-source <archivo> <fnv1a64>" con el hash de su texto
// sin retornos de carro, y "// aether-hlsl-compiler <origen>" con el
// compilador que la generó.
#include <d3dcompiler.h>
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string read(const std::string& path, bool& ok) {
  std::ifstream in(path, std::ios::binary);
  ok = bool(in);
  std::ostringstream s;
  s << in.rdbuf();
  return s.str();
}

std::uint64_t fnv(const std::string& text) {
  std::uint64_t h = 1469598103934665603ull;
  for (const unsigned char c : text) {
    if (c == '\r') continue;
    h ^= c;
    h *= 1099511628211ull;
  }
  return h;
}

std::string directory_of(const std::string& path) {
  const auto slash = path.find_last_of("/\\");
  return slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
}
std::string name_of(const std::string& path) {
  const auto slash = path.find_last_of("/\\");
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

struct Sources {
  std::vector<std::pair<std::string, std::uint64_t>> files;
  void add(const std::string& name, const std::string& text) {
    for (const auto& f : files)
      if (f.first == name) return;
    files.emplace_back(name, fnv(text));
  }
};

// Solo #include "x" del mismo directorio que la fuente.
class Include final : public ID3DInclude {
 public:
  Include(std::string dir, Sources& sources) : dir_(std::move(dir)), sources_(sources) {}
  HRESULT __stdcall Open(D3D_INCLUDE_TYPE, LPCSTR name, LPCVOID, LPCVOID* data, UINT* bytes) override {
    bool ok = false;
    auto* text = new std::string(read(dir_ + name, ok));
    if (!ok) {
      delete text;
      return E_FAIL;
    }
    sources_.add(name, *text);
    texts_.push_back(text);
    *data = text->data();
    *bytes = UINT(text->size());
    return S_OK;
  }
  HRESULT __stdcall Close(LPCVOID) override { return S_OK; }
  ~Include() {
    for (auto* t : texts_) delete t;
  }

 private:
  std::string dir_;
  Sources& sources_;
  std::vector<std::string*> texts_;
};

}  // namespace

int main(int argc, char** argv) {
  if (argc != 6) {
    std::fprintf(stderr, "uso: hlslc <fuente.hlsl> <entrada> <perfil> <nombre> <salida.h>\n");
    return 2;
  }
  const std::string source = argv[1], entry = argv[2], profile = argv[3], name = argv[4], output = argv[5];
  bool ok = false;
  const std::string text = read(source, ok);
  if (!ok) {
    std::fprintf(stderr, "hlslc: no se puede leer %s\n", source.c_str());
    return 1;
  }
  Sources sources;
  sources.add(name_of(source), text);
  Include include(directory_of(source), sources);
  // Sin optimizaciones que cambien el resultado en float: el shader tiene que
  // hacer las mismas operaciones que su emulación en C++.
  const UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_IEEE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_WARNINGS_ARE_ERRORS;
  ID3DBlob* code = nullptr;
  ID3DBlob* errors = nullptr;
  const HRESULT hr = D3DCompile(text.data(), text.size(), name_of(source).c_str(), nullptr, &include, entry.c_str(), profile.c_str(), flags, 0,
                                &code, &errors);
  if (errors) {
    std::fprintf(stderr, "%.*s\n", int(errors->GetBufferSize()), static_cast<const char*>(errors->GetBufferPointer()));
    errors->Release();
  }
  if (FAILED(hr) || !code) {
    std::fprintf(stderr, "hlslc: %s:%s (%s) no compila (0x%08lx)\n", source.c_str(), entry.c_str(), profile.c_str(), static_cast<unsigned long>(hr));
    return 1;
  }
  // Quién compiló: Wine lo dice en su propio ntdll; en Windows no existe.
  const bool wine = GetProcAddress(GetModuleHandleA("ntdll.dll"), "wine_get_version") != nullptr;
  std::ostringstream out;
  out << "// Generado por gpu/hlslc/hlslc a partir de shaders/" << name_of(source) << " (" << entry << ", " << profile
      << "). No editar a mano:\n// native/scripts/compile_gpu_shaders.sh lo regenera.\n";
  for (const auto& f : sources.files) {
    char hash[17];
    std::snprintf(hash, sizeof hash, "%016llx", static_cast<unsigned long long>(f.second));
    out << "// aether-hlsl-source " << f.first << ' ' << hash << '\n';
  }
  out << "// aether-hlsl-compiler " << (wine ? "wine-d3dcompiler_47" : "windows-d3dcompiler_47") << '\n';
  out << "#pragma once\n#include <cstddef>\n\nnamespace aether::rendering::gpu::shaders {\n\ninline constexpr unsigned char " << name << "[] = {";
  const auto* bytes = static_cast<const unsigned char*>(code->GetBufferPointer());
  const std::size_t size = code->GetBufferSize();
  for (std::size_t i = 0; i < size; ++i) {
    if (i % 16 == 0) out << "\n ";
    out << ' ' << unsigned(bytes[i]) << ',';
  }
  out << "\n};\n\n}  // namespace aether::rendering::gpu::shaders\n";
  code->Release();
  std::ofstream file(output, std::ios::binary);
  file << out.str();
  if (!file) {
    std::fprintf(stderr, "hlslc: no se puede escribir %s\n", output.c_str());
    return 1;
  }
  std::printf("hlslc: %s %s -> %s (%zu bytes)\n", entry.c_str(), profile.c_str(), output.c_str(), size);
  return 0;
}
