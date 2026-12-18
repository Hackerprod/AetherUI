// T7.2: algoritmo bidireccional de Unicode (UAX #9, Unicode 15.1).
//
// Uso: aether_text_bidi_test <carpeta> [carpeta UCD]
//  - <carpeta>: subconjunto versionado (native/tests/fixtures/bidi: BidiTest-subset.txt y
//    BidiCharacterTest-subset.txt). Si la carpeta tiene los ficheros oficiales BidiTest.txt y
//    BidiCharacterTest.txt, se usan esos.
//  - [carpeta UCD] (o la variable de entorno AETHER_UCD_DIR): ademas pasa los ficheros oficiales completos.
//
// Cada linea de BidiTest.txt se prueba con todas las direcciones de su mascara (automatica, LTR, RTL) y cada
// linea de BidiCharacterTest.txt con la suya: niveles tras L1 ('x' = retirado por X9), nivel del parrafo (solo
// BidiCharacterTest) y orden visual de L2 sin lo retirado. Cualquier diferencia hace fallar la prueba.
// Ademas: comprobaciones directas (frase hebreo/latin/cifras, aislamientos anidados, parentesis con equivalencia
// canonica, varios parrafos, entradas hostiles y errores de la API), un estres aleatorio determinista con
// invariantes y una medida de rendimiento.
#include "../src/rendering/text/bidi/unicode_bidi.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace bidi = aether::rendering::text::bidi;

static int failures = 0, checks = 0;
#define CHECK(c)                                                                     \
    do {                                                                             \
        ++checks;                                                                    \
        if (!(c)) {                                                                  \
            ++failures;                                                              \
            std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c);        \
        }                                                                            \
    } while (0)

namespace {

bool file_exists(const std::string& path) {
    std::ifstream in(path);
    return in.good();
}

std::string trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    const auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::vector<std::string> split_ws(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream in(s);
    std::string tok;
    while (in >> tok) out.push_back(tok);
    return out;
}

bool parse_class(const std::string& name, bidi::bidi_class& out) {
    static const char* const names[] = {"L",  "R",  "AL", "EN", "ES",  "ET",  "AN",  "CS",
                                        "NSM", "BN", "B",  "S",  "WS",  "ON",  "LRE", "LRO",
                                        "RLE", "RLO", "PDF", "LRI", "RLI", "FSI", "PDI"};
    for (std::size_t i = 0; i < bidi::bidi_class_count; ++i) {
        if (name == names[i]) {
            out = static_cast<bidi::bidi_class>(i);
            return true;
        }
    }
    return false;
}

// Niveles esperados ('x' = removed_level).
bool parse_levels(const std::string& s, std::vector<std::uint8_t>& out) {
    out.clear();
    for (const auto& tok : split_ws(s)) {
        if (tok == "x") out.push_back(bidi::removed_level);
        else {
            char* end = nullptr;
            const long v = std::strtol(tok.c_str(), &end, 10);
            if (*end || v < 0 || v > 127) return false;
            out.push_back(static_cast<std::uint8_t>(v));
        }
    }
    return true;
}

bool parse_indices(const std::string& s, std::vector<std::uint32_t>& out) {
    out.clear();
    for (const auto& tok : split_ws(s)) {
        char* end = nullptr;
        const unsigned long v = std::strtoul(tok.c_str(), &end, 10);
        if (*end) return false;
        out.push_back(static_cast<std::uint32_t>(v));
    }
    return true;
}

std::string join(const std::vector<std::uint8_t>& v) {
    std::string s;
    for (auto l : v) {
        if (!s.empty()) s += ' ';
        s += l == bidi::removed_level ? std::string("x") : std::to_string(l);
    }
    return s;
}
std::string join(const std::vector<std::uint32_t>& v) {
    std::string s;
    for (auto l : v) {
        if (!s.empty()) s += ' ';
        s += std::to_string(l);
    }
    return s;
}

struct suite_count {
    std::size_t cases = 0;   // casos ejecutados (en BidiTest, uno por direccion de la mascara)
    std::size_t passed = 0;
    std::size_t lines = 0;   // lineas de datos
    bool parse_error = false;
};

int reported = 0;
void report(const char* file, std::size_t line_no, const std::string& what) {
    if (reported++ < 25) std::fprintf(stderr, "  %s:%zu: %s\n", file, line_no, what.c_str());
}

// Niveles tras L1 y orden visual de la linea completa.
bool run_line(bidi::bidi_result& r, std::vector<std::uint8_t>& levels, std::vector<std::uint32_t>& order) {
    const std::size_t n = r.levels.size();
    if (bidi::line_levels(r, 0, n, levels) != bidi::status::ok) return false;
    return bidi::reorder_line(r, 0, n, order) == bidi::status::ok;
}

suite_count run_bidi_test(const std::string& path) {
    suite_count c;
    std::ifstream in(path);
    if (!in) {
        c.parse_error = true;
        return c;
    }
    std::string raw;
    std::size_t line_no = 0;
    std::vector<std::uint8_t> expected_levels, levels;
    std::vector<std::uint32_t> expected_order, order;
    std::vector<bidi::bidi_class> classes;
    bidi::bidi_result r;
    bool have_levels = false, have_order = false;
    while (std::getline(in, raw)) {
        ++line_no;
        const auto hash = raw.find('#');
        const std::string line = trim(hash == std::string::npos ? raw : raw.substr(0, hash));
        if (line.empty()) continue;
        if (line.rfind("@Levels:", 0) == 0) {
            have_levels = parse_levels(line.substr(8), expected_levels);
            if (!have_levels) c.parse_error = true;
            continue;
        }
        if (line.rfind("@Reorder:", 0) == 0) {
            have_order = parse_indices(line.substr(9), expected_order);
            if (!have_order) c.parse_error = true;
            continue;
        }
        if (line[0] == '@') continue;
        const auto semi = line.find(';');
        if (semi == std::string::npos || !have_levels || !have_order) {
            c.parse_error = true;
            continue;
        }
        classes.clear();
        bool ok = true;
        for (const auto& tok : split_ws(line.substr(0, semi))) {
            bidi::bidi_class cl = bidi::bidi_class::L;
            if (!parse_class(tok, cl)) ok = false;
            classes.push_back(cl);
        }
        const unsigned long bits = std::strtoul(trim(line.substr(semi + 1)).c_str(), nullptr, 16);
        if (!ok || classes.size() != expected_levels.size() || bits == 0 || bits > 7) {
            c.parse_error = true;
            continue;
        }
        ++c.lines;
        static const bidi::direction dirs[] = {bidi::direction::auto_ltr, bidi::direction::ltr, bidi::direction::rtl};
        for (int b = 0; b < 3; ++b) {
            if (!(bits & (1u << b))) continue;
            ++c.cases;
            const bool good = bidi::resolve_classes(classes, dirs[b], r) == bidi::status::ok &&
                              run_line(r, levels, order) && levels == expected_levels && order == expected_order;
            if (good) ++c.passed;
            else report(path.c_str(), line_no, "dir " + std::to_string(b) + " niveles [" + join(levels) +
                                                   "] esperados [" + join(expected_levels) + "] orden [" +
                                                   join(order) + "] esperado [" + join(expected_order) + "]");
        }
    }
    return c;
}

suite_count run_character_test(const std::string& path) {
    suite_count c;
    std::ifstream in(path);
    if (!in) {
        c.parse_error = true;
        return c;
    }
    std::string raw;
    std::size_t line_no = 0;
    std::vector<std::uint8_t> expected_levels, levels;
    std::vector<std::uint32_t> expected_order, order;
    std::vector<char32_t> text;
    bidi::bidi_result r;
    while (std::getline(in, raw)) {
        ++line_no;
        const auto hash = raw.find('#');
        const std::string line = trim(hash == std::string::npos ? raw : raw.substr(0, hash));
        if (line.empty()) continue;
        std::vector<std::string> f;
        std::size_t start = 0;
        for (;;) {
            const auto semi = line.find(';', start);
            f.push_back(line.substr(start, semi == std::string::npos ? std::string::npos : semi - start));
            if (semi == std::string::npos) break;
            start = semi + 1;
        }
        if (f.size() != 5) {
            c.parse_error = true;
            continue;
        }
        text.clear();
        for (const auto& tok : split_ws(f[0])) text.push_back(static_cast<char32_t>(std::strtoul(tok.c_str(), nullptr, 16)));
        const int dir = std::atoi(trim(f[1]).c_str());
        const int para = std::atoi(trim(f[2]).c_str());
        if (!parse_levels(f[3], expected_levels) || !parse_indices(f[4], expected_order) ||
            expected_levels.size() != text.size() || dir < 0 || dir > 2) {
            c.parse_error = true;
            continue;
        }
        ++c.lines;
        ++c.cases;
        const bidi::direction d = dir == 0 ? bidi::direction::ltr : dir == 1 ? bidi::direction::rtl : bidi::direction::auto_ltr;
        const bool good = bidi::resolve(text, d, r) == bidi::status::ok && run_line(r, levels, order) &&
                          r.paragraphs.size() == 1 && r.paragraphs[0].level == para && levels == expected_levels &&
                          order == expected_order;
        if (good) ++c.passed;
        else report(path.c_str(), line_no, "niveles [" + join(levels) + "] esperados [" + join(expected_levels) +
                                               "] orden [" + join(order) + "] esperado [" + join(expected_order) + "]");
    }
    return c;
}

bool run_suites(const std::string& dir, bool official_only) {
    std::string bt = dir + "/BidiTest.txt", bct = dir + "/BidiCharacterTest.txt";
    if (!official_only) {
        if (!file_exists(bt)) bt = dir + "/BidiTest-subset.txt";
        if (!file_exists(bct)) bct = dir + "/BidiCharacterTest-subset.txt";
    }
    const suite_count a = run_bidi_test(bt);
    const suite_count b = run_character_test(bct);
    std::printf("%s: %zu/%zu casos (%zu lineas)%s\n", bt.c_str(), a.passed, a.cases, a.lines,
                a.parse_error ? " ERROR DE LECTURA" : "");
    std::printf("%s: %zu/%zu casos (%zu lineas)%s\n", bct.c_str(), b.passed, b.cases, b.lines,
                b.parse_error ? " ERROR DE LECTURA" : "");
    const bool ok = !a.parse_error && !b.parse_error && a.cases > 0 && b.cases > 0 && a.passed == a.cases &&
                    b.passed == b.cases;
    CHECK(ok);
    return ok;
}

std::vector<std::uint8_t> levels_of(const std::vector<char32_t>& text, bidi::direction d,
                                    std::vector<std::uint32_t>* order = nullptr) {
    bidi::bidi_result r;
    std::vector<std::uint8_t> lv;
    if (bidi::resolve(text, d, r) != bidi::status::ok) return {};
    if (bidi::line_levels(r, 0, text.size(), lv) != bidi::status::ok) return {};
    if (order && bidi::reorder_line(r, 0, text.size(), *order) != bidi::status::ok) return {};
    return lv;
}

void direct_checks() {
    using V8 = std::vector<std::uint8_t>;
    using V32 = std::vector<std::uint32_t>;
    // Tablas y ayudas.
    CHECK(bidi::class_of(U'a') == bidi::bidi_class::L);
    CHECK(bidi::class_of(0x05D0) == bidi::bidi_class::R);
    CHECK(bidi::class_of(0x0627) == bidi::bidi_class::AL);
    CHECK(bidi::class_of(U'1') == bidi::bidi_class::EN);
    CHECK(bidi::class_of(0x0661) == bidi::bidi_class::AN);
    CHECK(bidi::class_of(0x2067) == bidi::bidi_class::RLI);
    CHECK(bidi::class_of(0x200D) == bidi::bidi_class::BN);
    CHECK(bidi::class_of(0x20CF) == bidi::bidi_class::ET);    // sin asignar, por defecto ET
    CHECK(bidi::class_of(0x05FF) == bidi::bidi_class::R);     // sin asignar en el bloque hebreo
    CHECK(bidi::class_of(0x10FFFF) == bidi::bidi_class::BN);  // no caracter
    CHECK(bidi::class_of(0x110000) == bidi::bidi_class::ON);
    CHECK(bidi::mirror_of(U'(') == U')' && bidi::mirror_of(0x2329) == 0x232A && bidi::mirror_of(U'a') == U'a');
    char32_t pair = 0;
    CHECK(bidi::bracket_of(U'[', &pair) == bidi::bracket_type::open && pair == U']');
    CHECK(bidi::bracket_of(0x3009, &pair) == bidi::bracket_type::close && pair == 0x3008);
    CHECK(bidi::bracket_of(U'<') == bidi::bracket_type::none);
    CHECK(bidi::bracket_canonical(0x2329) == 0x3008 && bidi::bracket_canonical(0x232A) == 0x3009);

    // Frase hebreo/latin/cifras en parrafo LTR: "abc אבג 123 def".
    {
        const std::vector<char32_t> t = {U'a', U'b', U'c', U' ', 0x05D0, 0x05D1, 0x05D2, U' ',
                                         U'1', U'2', U'3', U' ', U'd', U'e', U'f'};
        V32 order;
        CHECK(levels_of(t, bidi::direction::auto_ltr, &order) == (V8{0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 0, 0, 0, 0}));
        CHECK(order == (V32{0, 1, 2, 3, 8, 9, 10, 7, 6, 5, 4, 11, 12, 13, 14}));
    }
    // Aislamientos anidados: "a RLI א LRI b PDI ב PDI c".
    {
        const std::vector<char32_t> t = {U'a', 0x2067, 0x05D0, 0x2066, U'b', 0x2069, 0x05D1, 0x2069, U'c'};
        V32 order;
        CHECK(levels_of(t, bidi::direction::ltr, &order) == (V8{0, 0, 1, 1, 2, 1, 1, 0, 0}));
        CHECK(order == (V32{0, 1, 6, 5, 4, 3, 2, 7, 8}));
        // FSI con primer fuerte hebreo dentro: se comporta como RLI.
        std::vector<char32_t> f = t;
        f[1] = 0x2068;
        CHECK(levels_of(f, bidi::direction::ltr) == (V8{0, 0, 1, 1, 2, 1, 1, 0, 0}));
    }
    // Parentesis (ejemplo de UAX #9 3.3.5 en parrafo RTL).
    {
        const std::vector<char32_t> t = {0x05D0, 0x05D1, 0x28, 0x05D2, 0x05D3, 0x5B, 0x26,
                                         U'e', U'f', 0x5D, 0x2E, 0x29, U'g', U'h'};
        V32 order;
        CHECK(levels_of(t, bidi::direction::rtl, &order) == (V8{1, 1, 1, 1, 1, 1, 1, 2, 2, 1, 1, 1, 2, 2}));
        CHECK(order == (V32{12, 13, 11, 10, 9, 7, 8, 6, 5, 4, 3, 2, 1, 0}));
    }
    // Equivalencia canonica de BD16: U+2329 se empareja con U+3009 y U+3008 con U+232A; '(' no con ']'.
    {
        CHECK(levels_of({U'a', 0x2329, U'b', 0x3009}, bidi::direction::rtl) == (V8{2, 2, 2, 2}));
        CHECK(levels_of({U'a', 0x3008, U'b', 0x232A}, bidi::direction::rtl) == (V8{2, 2, 2, 2}));
        CHECK(levels_of({U'a', 0x28, U'b', 0x5D}, bidi::direction::rtl) == (V8{2, 2, 2, 1}));
    }
    // Varios parrafos (P1) y L1 con espacios finales y tabulador.
    {
        bidi::bidi_result r;
        const std::vector<char32_t> t = {0x05D0, U' ', U'\n', U'a', U'\t', 0x05D1, U' '};
        CHECK(bidi::resolve(t, bidi::direction::auto_ltr, r) == bidi::status::ok);
        CHECK(r.paragraphs.size() == 2 && r.paragraphs[0].level == 1 && r.paragraphs[1].level == 0 &&
              r.paragraphs[0].end == 3 && r.paragraphs[1].begin == 3);
        V8 lv;
        CHECK(bidi::line_levels(r, 0, 3, lv) == bidi::status::ok && lv == (V8{1, 1, 1}));
        CHECK(bidi::line_levels(r, 3, 7, lv) == bidi::status::ok && lv == (V8{0, 0, 1, 0}));
        CHECK(r.paragraph_level_at(1) == 1 && r.paragraph_level_at(5) == 0);
        V32 order;
        CHECK(bidi::reorder_line(r, 3, 7, order) == bidi::status::ok && order == (V32{3, 4, 5, 6}));
    }
    // Lo retirado por X9: fuera del orden con skip, dentro con keep.
    {
        bidi::bidi_result r;
        const std::vector<char32_t> t = {U'a', 0x202B, U'b', 0x202C, U'c'};  // a RLE b PDF c
        CHECK(bidi::resolve(t, bidi::direction::ltr, r) == bidi::status::ok);
        V8 lv;
        CHECK(bidi::line_levels(r, 0, 5, lv) == bidi::status::ok && lv == (V8{0, 0xFF, 2, 0xFF, 0}));
        CHECK(bidi::line_levels(r, 0, 5, lv, bidi::removed_policy::keep) == bidi::status::ok &&
              lv == (V8{0, 0, 2, 2, 0}));
        V32 order;
        CHECK(bidi::reorder_line(r, 0, 5, order) == bidi::status::ok && order == (V32{0, 2, 4}));
        CHECK(bidi::reorder_line(r, 0, 5, order, bidi::removed_policy::keep) == bidi::status::ok &&
              order == (V32{0, 1, 2, 3, 4}));
    }
    // Entradas hostiles: 300 incrustaciones, 300 FSI sin cerrar, 10000 parentesis abiertos y anidados.
    {
        std::vector<char32_t> t(300, 0x202B);
        t.push_back(U'a');
        auto lv = levels_of(t, bidi::direction::ltr);
        // RLE sube a 1, 3, ..., 125 (63 validos) y el resto desborda; 'a' (L) en nivel impar 125 queda en 126.
        CHECK(lv.size() == 301 && lv.back() == 126);
        std::vector<char32_t> u(300, 0x2068);
        u.push_back(0x05D0);
        CHECK(levels_of(u, bidi::direction::auto_ltr).size() == 301);
        std::vector<char32_t> v;
        for (int i = 0; i < 10000; ++i) v.push_back(i % 2 ? U'(' : U'[');
        for (int i = 0; i < 10000; ++i) v.push_back(i % 2 ? U']' : U')');
        CHECK(levels_of(v, bidi::direction::rtl).size() == 20000);
    }
    // Errores de la API.
    {
        bidi::bidi_result r;
        std::vector<char32_t> big(bidi::max_input_length + 1, U'a');
        CHECK(bidi::resolve(big, bidi::direction::ltr, r) == bidi::status::too_long);
        const std::vector<bidi::bidi_class> bad = {static_cast<bidi::bidi_class>(200)};
        CHECK(bidi::resolve_classes(bad, bidi::direction::ltr, r) == bidi::status::invalid_argument);
        CHECK(bidi::resolve(std::vector<char32_t>{U'a'}, static_cast<bidi::direction>(9), r) ==
              bidi::status::invalid_argument);
        CHECK(bidi::resolve(std::vector<char32_t>{U'a', U'b'}, bidi::direction::ltr, r) == bidi::status::ok);
        V8 lv;
        CHECK(bidi::line_levels(r, 1, 3, lv) == bidi::status::invalid_argument);
        CHECK(bidi::line_levels(r, 2, 1, lv) == bidi::status::invalid_argument);
        CHECK(bidi::resolve(std::vector<char32_t>{}, bidi::direction::auto_ltr, r) == bidi::status::ok &&
              r.levels.empty() && r.paragraphs.empty());
    }
}

// Estres determinista: textos aleatorios con todos los formatos explicitos, parentesis, varios parrafos y lineas
// aleatorias. Invariantes: niveles <= 126 (o retirado), el orden visual es una permutacion de lo no retirado y
// con keep de toda la linea.
void stress() {
    static const char32_t pool[] = {U'a', U'b', 0x05D0, 0x05D1, 0x0627, 0x0661, U'1', U'2', U'+', U'-', U'$', U',',
                                    U'.', U':', 0x0300, 0x200D, 0x00AD, U' ', U'\t', U'\n', 0x2029, U'!', U'(', U')',
                                    U'[', U']', 0x2329, 0x232A, 0x3008, 0x3009, 0x202A, 0x202B, 0x202C, 0x202D, 0x202E,
                                    0x2066, 0x2067, 0x2068, 0x2069, 0x110000, 0xD800, 0xFFFF};
    std::uint64_t state = 0x9E3779B97F4A7C15ull;
    const auto next = [&]() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<std::uint32_t>(state >> 33);
    };
    bidi::bidi_result r;
    std::vector<std::uint8_t> lv;
    std::vector<std::uint32_t> order;
    std::vector<char32_t> t;
    bool ok = true;
    for (int iter = 0; iter < 20000 && ok; ++iter) {
        t.clear();
        const std::uint32_t len = next() % 200;
        for (std::uint32_t i = 0; i < len; ++i) t.push_back(pool[next() % std::size(pool)]);
        const auto dir = static_cast<bidi::direction>(next() % 3);
        if (bidi::resolve(t, dir, r) != bidi::status::ok) {
            ok = false;
            break;
        }
        const std::size_t b = len ? next() % (len + 1) : 0, e = b + (len - b ? next() % (len - b + 1) : 0);
        for (int pol = 0; pol < 2 && ok; ++pol) {
            const auto policy = pol ? bidi::removed_policy::keep : bidi::removed_policy::skip;
            ok = bidi::line_levels(r, b, e, lv, policy) == bidi::status::ok &&
                 bidi::reorder_line(r, b, e, order, policy) == bidi::status::ok && lv.size() == e - b;
            std::vector<std::uint8_t> seen(e - b, 0);
            std::size_t expected = 0;
            for (std::size_t k = 0; ok && k < lv.size(); ++k) {
                if (lv[k] == bidi::removed_level) ok = !pol;
                else {
                    ok = lv[k] <= 126;
                    ++expected;
                }
            }
            for (auto v : order) {
                if (!ok) break;
                ok = v >= b && v < e && !seen[v - b] && lv[v - b] != bidi::removed_level;
                if (ok) seen[v - b] = 1;
            }
            ok = ok && order.size() == expected;
        }
    }
    CHECK(ok);
}

void throughput() {
    // Parrafo largo mezclado: latin, hebreo, arabe, cifras, parentesis, aislamientos.
    const std::u32string piece =
        U"The quick brown fox (\u05E9\u05DC\u05D5\u05DD \u05E2\u05D5\u05DC\u05DD) jumps 123,45 "
        U"\u0645\u0631\u062D\u0628\u0627 [\u0661\u0662\u0663] \u2067abc\u2069 over \u05D0-\u05D1. ";
    std::vector<char32_t> text;
    while (text.size() + piece.size() <= 1000000) text.insert(text.end(), piece.begin(), piece.end());
    bidi::bidi_result r;
    std::vector<std::uint32_t> order;
    (void)bidi::resolve(text, bidi::direction::auto_ltr, r);  // calienta el espacio de trabajo
    const int reps = 3;
    double best_resolve = 1e30, best_line = 1e30;
    for (int i = 0; i < reps; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        const bool a = bidi::resolve(text, bidi::direction::auto_ltr, r) == bidi::status::ok;
        const auto t1 = std::chrono::steady_clock::now();
        const bool b = bidi::reorder_line(r, 0, text.size(), order) == bidi::status::ok;
        const auto t2 = std::chrono::steady_clock::now();
        CHECK(a && b && order.size() == text.size());
        best_resolve = std::min(best_resolve, std::chrono::duration<double, std::milli>(t1 - t0).count());
        best_line = std::min(best_line, std::chrono::duration<double, std::milli>(t2 - t1).count());
    }
    std::printf("rendimiento: %zu codigos; resolve %.2f ms (%.0f codigos/ms), L1+L2 de una linea %.2f ms "
                "(%.0f codigos/ms), total %.0f codigos/ms\n",
                text.size(), best_resolve, text.size() / best_resolve, best_line, text.size() / best_line,
                text.size() / (best_resolve + best_line));
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "uso: %s <carpeta de pruebas bidi> [carpeta UCD con BidiTest.txt]\n", argv[0]);
        return 2;
    }
    direct_checks();
    stress();
    run_suites(argv[1], false);
    const char* ucd = argc >= 3 ? argv[2] : std::getenv("AETHER_UCD_DIR");
    if (ucd && *ucd) run_suites(ucd, true);
    throughput();
    std::printf("%d/%d comprobaciones correctas\n", checks - failures, checks);
    return failures ? 1 : 0;
}
