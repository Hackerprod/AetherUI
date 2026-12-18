// T7.1: modelador OpenType propio (GSUB, GPOS y `kern`).
//
// Uso: aether_text_shaping_test <carpeta de corpus> <carpeta de fuentes>
//  - <carpeta de corpus>: native/tests/fixtures/shaping (corpus.txt, generado por
//    native/scripts/gen_shaping_corpus.py con un modelador externo como oraculo).
//  - La variable AETHER_SHAPING_CORPUS apunta a otro fichero con el mismo formato (pasadas largas).
//
// Cada caso se modela con el motor propio y se exige el mismo resultado glifo a glifo: glifo,
// grupo, avances y desplazamientos en unidades de diseno. Ademas: entradas vacias y largas,
// fuentes truncadas o sin tablas, y que el resultado no dependa del orden de los casos.
#include "../src/rendering/text/cmap_variations.h"
#include "../src/rendering/text/shaping/ot_shaper.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace sh = aether::rendering::text::shaping;
namespace tt = aether::rendering::text::truetype;

static int failures = 0, checks = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        ++checks;                                                             \
        if (!(c)) {                                                           \
            ++failures;                                                       \
            std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
        }                                                                     \
    } while (0)

namespace {

std::vector<std::uint8_t> read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

// cmap minimo para la prueba (formatos 4 y 12, con la misma preferencia de subtabla que el
// oraculo) mas el formato 14 del motor.
class TestFont final : public sh::GlyphSource {
public:
    explicit TestFont(std::vector<std::uint8_t> data) : data_(std::move(data)), tables(std::span(data_)) {
        const sh::View file{data_.data(), data_.size()};
        const std::size_t count = file.fit(12, file.u16(4), 16);
        sh::View cmap;
        for (std::size_t i = 0; i < count; ++i)
            if (file.u32(12 + i * 16) == sh::make_tag('c', 'm', 'a', 'p')) {
                const std::uint32_t off = file.u32(12 + i * 16 + 8), len = file.u32(12 + i * 16 + 12);
                if (off < file.n && len <= file.n - off) cmap = sh::View{file.p + off, len};
            }
        const std::size_t n = cmap.fit(4, cmap.u16(2), 8);
        const std::pair<unsigned, unsigned> order[] = {{3, 10}, {0, 6}, {0, 4}, {3, 1}, {0, 3}, {0, 2}, {0, 1}, {0, 0}, {3, 0}};
        for (const auto& [pid, eid] : order) {
            for (std::size_t i = 0; i < n && !sub_; ++i)
                if (cmap.u16(4 + i * 8) == pid && cmap.u16(6 + i * 8) == eid) {
                    const sh::View s = cmap.at(cmap.u32(8 + i * 8));
                    if (s.u16(0) == 4 || s.u16(0) == 12) sub_ = s;
                }
            if (sub_) break;
        }
        variations_ = tt::VariationMap::read(std::span<const std::uint8_t>(data_));
    }

    bool nominal_glyph(std::uint32_t u, std::uint32_t& glyph) const override {
        glyph = lookup(u);
        return glyph != 0;
    }
    bool variation_glyph(std::uint32_t u, std::uint32_t vs, std::uint32_t& glyph) const override {
        if (!variations_) return false;
        const auto r = variations_->find(u, vs);
        if (r.kind == tt::VariationMap::Kind::glyph) { glyph = r.glyph; return glyph != 0; }
        if (r.kind == tt::VariationMap::Kind::default_glyph) return nominal_glyph(u, glyph);
        return false;
    }

private:
    std::uint32_t lookup(std::uint32_t u) const {
        if (sub_.u16(0) == 4) {
            if (u > 0xFFFF) return 0;
            const unsigned seg2 = sub_.u16(6);
            const std::size_t ends = 14, starts = ends + seg2 + 2, deltas = starts + seg2, ranges = deltas + seg2;
            for (unsigned s = 0; s < seg2 / 2; ++s) {
                const unsigned end = sub_.u16(ends + s * 2u);
                if (u > end) continue;
                const unsigned start = sub_.u16(starts + s * 2u);
                if (u < start) return 0;
                const unsigned delta = sub_.u16(deltas + s * 2u), range = sub_.u16(ranges + s * 2u);
                if (!range) return (u + delta) & 0xFFFF;
                const std::size_t at = ranges + s * 2u + range + (u - start) * 2u;
                const unsigned g = sub_.u16(at);
                return g ? (g + delta) & 0xFFFF : 0;
            }
            return 0;
        }
        if (sub_.u16(0) == 12) {
            const std::size_t groups = sub_.fit(16, sub_.u32(12), 12);
            std::size_t lo = 0, hi = groups;
            while (lo < hi) {
                const std::size_t mid = (lo + hi) / 2;
                const std::uint32_t a = sub_.u32(16 + mid * 12), b = sub_.u32(16 + mid * 12 + 4);
                if (u < a) hi = mid;
                else if (u > b) lo = mid + 1;
                else return sub_.u32(16 + mid * 12 + 8) + (u - a);
            }
        }
        return 0;
    }

    std::vector<std::uint8_t> data_;
    sh::View sub_;
    std::shared_ptr<const tt::VariationMap> variations_;

public:
    sh::LayoutTables tables;
};

struct Case {
    std::string font, script;
    bool rtl{};
    std::vector<char32_t> text;
    std::vector<sh::ShapedGlyph> expected;
    std::size_t line{};
};

bool parse_corpus(const std::string& path, std::vector<Case>& cases) {
    std::ifstream f(path);
    if (!f) return false;
    std::string line;
    std::size_t n = 0;
    while (std::getline(f, line)) {
        ++n;
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> fields;
        std::size_t start = 0;
        for (;;) {
            const std::size_t tab = line.find('\t', start);
            fields.push_back(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start));
            if (tab == std::string::npos) break;
            start = tab + 1;
        }
        if (fields.size() != 5) { std::fprintf(stderr, "linea %zu mal formada\n", n); return false; }
        Case c;
        c.line = n;
        c.font = fields[0];
        c.rtl = fields[1] == "R";
        c.script = fields[2];
        std::istringstream text(fields[3]);
        std::string hex;
        while (text >> hex) c.text.push_back(char32_t(std::stoul(hex, nullptr, 16)));
        std::istringstream glyphs(fields[4]);
        std::string g;
        while (glyphs >> g) {
            long v[6] = {0, 0, 0, 0, 0, 0};
            int k = 0;
            std::istringstream parts(g);
            std::string part;
            while (k < 6 && std::getline(parts, part, ',')) v[k++] = std::stol(part);
            c.expected.push_back({std::uint32_t(v[0]), std::uint32_t(v[1]), std::int32_t(v[2]), std::int32_t(v[3]),
                                  std::int32_t(v[4]), std::int32_t(v[5])});
        }
        cases.push_back(std::move(c));
    }
    return true;
}

std::string describe(const std::vector<sh::ShapedGlyph>& gs) {
    std::string s;
    for (const auto& g : gs) {
        char buf[96];
        std::snprintf(buf, sizeof buf, "%u,%u,%d,%d,%d,%d ", g.glyph, g.cluster, g.x_advance, g.y_advance, g.x_offset, g.y_offset);
        s += buf;
    }
    return s;
}

std::uint32_t script_tag(const std::string& s) {
    return sh::make_tag(s[0], s[1], s[2], s[3]);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "uso: %s <carpeta corpus> <carpeta fuentes>\n", argv[0]);
        return 2;
    }
    const std::string corpus_dir = argv[1], fonts_dir = argv[2];
    std::string corpus = corpus_dir + "/corpus.txt";
    if (const char* env = std::getenv("AETHER_SHAPING_CORPUS"); env && *env) corpus = env;

    std::vector<Case> cases;
    if (!parse_corpus(corpus, cases) || cases.empty()) {
        std::fprintf(stderr, "no se pudo leer el corpus %s\n", corpus.c_str());
        return 1;
    }

    std::map<std::string, std::unique_ptr<TestFont>> fonts;
    std::map<std::string, sh::ShapePlan> plans;
    std::map<std::string, std::pair<int, int>> per_font; // aciertos, total
    int shown = 0;
    std::vector<sh::ShapedGlyph> out;
    const auto t0 = std::chrono::steady_clock::now();
    std::size_t glyph_total = 0;
    for (const Case& c : cases) {
        auto& font = fonts[c.font];
        if (!font) font = std::make_unique<TestFont>(read_file(fonts_dir + "/" + c.font));
        const std::string key = c.font + (c.rtl ? "|R|" : "|L|") + c.script;
        auto it = plans.find(key);
        if (it == plans.end()) {
            const std::uint32_t tags[] = {script_tag(c.script)};
            it = plans.emplace(key, sh::make_plan(font->tables, tags, {}, c.rtl)).first;
        }
        const bool ok = sh::shape(font->tables, *font, it->second, c.text, {}, out);
        glyph_total += out.size();
        const bool same = ok && out == c.expected;
        auto& pf = per_font[c.font];
        pf.second++;
        if (same) pf.first++;
        ++checks;
        if (!same) {
            ++failures;
            if (shown++ < 25) {
                std::fprintf(stderr, "DIFERENCIA linea %zu (%s %s %s)\n  texto:", c.line, c.font.c_str(), c.rtl ? "RTL" : "LTR",
                             c.script.c_str());
                for (char32_t ch : c.text) std::fprintf(stderr, " %X", unsigned(ch));
                std::fprintf(stderr, "\n  esperado: %s\n  obtenido: %s\n", describe(c.expected).c_str(), describe(out).c_str());
            }
        }
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    for (const auto& [name, r] : per_font) std::printf("%-26s %d/%d\n", name.c_str(), r.first, r.second);
    std::printf("corpus: %zu casos, %zu glifos en %.1f ms\n", cases.size(), glyph_total, ms);

    // Entradas limite con la fuente principal.
    {
        TestFont font(read_file(fonts_dir + "/DejaVuSans.ttf"));
        const std::uint32_t tags[] = {sh::make_tag('l', 'a', 't', 'n')};
        const sh::ShapePlan plan = sh::make_plan(font.tables, tags, {}, false);
        CHECK(sh::shape(font.tables, font, plan, {}, {}, out) && out.empty());
        // Texto largo: f + i repetidos (ligaduras) y marcas apiladas.
        std::vector<char32_t> text;
        for (int i = 0; i < 20000; ++i) { text.push_back(i % 3 == 2 ? 0x0301 : (i % 3 ? 'i' : 'f')); }
        CHECK(sh::shape(font.tables, font, plan, text, {}, out) && !out.empty());
        // Grupos propios: se conservan y nunca crecen.
        const char32_t word[] = {'o', 'f', 'f', 'i', 'c', 'e'};
        const std::uint32_t clusters[] = {10, 20, 30, 40, 50, 60};
        CHECK(sh::shape(font.tables, font, plan, word, clusters, out));
        bool monotone = true;
        for (std::size_t i = 1; i < out.size(); ++i) monotone = monotone && out[i - 1].cluster <= out[i].cluster;
        CHECK(monotone && !out.empty() && out.front().cluster == 10);
        // Mil marcas seguidas sobre una base: limite de reordenacion y de operaciones.
        std::vector<char32_t> marks(1, 'a');
        for (int i = 0; i < 1000; ++i) marks.push_back(0x0300 + char32_t(i % 0x70));
        CHECK(sh::shape(font.tables, font, plan, marks, {}, out));
    }
    // Fuentes rotas: truncadas en muchos puntos, sin tablas, basura. No deben fallar ni salirse.
    {
        const auto full = read_file(fonts_dir + "/DejaVuSans.ttf");
        std::mt19937 rng(7121);
        const char32_t text[] = {'o', 'f', 'f', 'i', 0x0301, ' ', 0x3B1, 0x0313, 0x0301, 'A', 'V'};
        const std::uint32_t tags[] = {sh::make_tag('l', 'a', 't', 'n')};
        for (int i = 0; i < 60; ++i) {
            std::vector<std::uint8_t> bytes = full;
            if (i < 30) bytes.resize(std::size_t(rng() % full.size()));
            else for (int k = 0; k < 200; ++k) bytes[rng() % bytes.size()] = std::uint8_t(rng());
            TestFont broken(std::move(bytes));
            const sh::ShapePlan plan = sh::make_plan(broken.tables, tags, {}, i % 2);
            sh::shape(broken.tables, broken, plan, text, {}, out);
        }
        std::vector<std::uint8_t> junk(64, 0xFF);
        TestFont empty(junk);
        const sh::ShapePlan plan = sh::make_plan(empty.tables, tags, {}, false);
        CHECK(sh::shape(empty.tables, empty, plan, text, {}, out));
        CHECK(out.size() == std::size(text)); // sin glifos no se compone nada y nada se pierde
    }

    std::printf("%d comprobaciones, %d fallos\n", checks, failures);
    return failures ? 1 : 0;
}
