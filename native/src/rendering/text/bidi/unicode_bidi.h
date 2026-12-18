#pragma once
// Algoritmo bidireccional de Unicode (UAX #9, revision de Unicode 15.1; T7.2 del roadmap del render propio).
//
// Implementacion completa y solo de cabecera, sin mas dependencia que la biblioteca estandar:
//
//  - P1: el texto se parte en parrafos en cada separador de parrafo (clase B, que queda al final de su parrafo).
//  - P2/P3: nivel del parrafo por el primer fuerte (saltando aislamientos), o forzado a LTR o RTL.
//  - X1-X8: incrustaciones, sustituciones y aislamientos con la pila de estado de 125 niveles (max_depth) y los
//    contadores de desbordamiento; FSI resuelve su direccion con P2/P3 sobre su contenido.
//  - X9: los caracteres retirados (BN, LRE, RLE, LRO, RLO, PDF) quedan con nivel `removed_level` y no participan.
//  - X10/BD13: tramos de nivel y secuencias de tramos aisladas, con sos/eos.
//  - W1-W7, N0 (parejas de parentesis BD16 con pila de 63 y equivalencia canonica U+2329/U+3008 y U+232A/U+3009),
//    N1-N2, I1-I2.
//  - L1 por linea (separadores de segmento y de parrafo, espacios y aislamientos al final o antes de ellos) y L2
//    (orden visual de una linea). `mirror_of` es la ayuda para L4.
//
// Entrada hostil: todo indice esta acotado, no hay recursion, la memoria es lineal en la entrada y reutilizable
// entre llamadas (el resultado guarda su espacio de trabajo), y hay un tope de longitud (`max_input_length`) que
// se rechaza limpiamente. Ninguna excepcion sale de la API: cada funcion devuelve un `status`.
//
// Tablas: bidi_tables.inc, generado por native/scripts/gen_bidi_tables.py de la UCD 15.1.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <utility>
#include <vector>

namespace aether::rendering::text::bidi {

// Bidi_Class. El orden no importa fuera de esta cabecera; `bidi_class_count` acota los valores validos.
enum class bidi_class : std::uint8_t {
    L, R, AL, EN, ES, ET, AN, CS, NSM, BN, B, S, WS, ON, LRE, LRO, RLE, RLO, PDF, LRI, RLI, FSI, PDI
};
inline constexpr std::size_t bidi_class_count = 23;

enum class bracket_type : std::uint8_t { none, open, close };

// Direccion del parrafo: automatica (P2/P3, LTR si no hay fuerte) o forzada.
enum class direction : std::uint8_t { auto_ltr, ltr, rtl };

enum class status : std::uint8_t {
    ok,
    too_long,          // mas de max_input_length codigos
    out_of_memory,     // fallo al reservar memoria
    invalid_argument,  // clase o direccion fuera de rango, o tramo de linea fuera del texto
};

// Que hacer con los caracteres retirados por X9 en una linea.
enum class removed_policy : std::uint8_t {
    skip,  // nivel removed_level en line_levels; fuera del orden visual (lo que piden los ficheros de prueba)
    keep,  // nivel del caracter anterior de la linea (o el del parrafo si estan en el tramo que L1 reinicia o
           // al principio); entran en el orden visual
};

inline constexpr std::size_t max_input_length = std::size_t{1} << 20;
inline constexpr std::uint8_t max_depth = 125;
inline constexpr std::uint8_t removed_level = 0xFF;
inline constexpr std::size_t max_bracket_stack = 63;

namespace detail {

struct class_range {
    char32_t first;
    char32_t last;
    bidi_class cls;
};
struct bracket_entry {
    char32_t cp;
    char32_t pair;
    bracket_type type;
};
struct mirror_entry {
    char32_t cp;
    char32_t other;
};

#include "bidi_tables.inc"

constexpr bidi_class search_class(char32_t cp) noexcept {
    std::size_t lo = 0, hi = std::size(bidi_class_ranges);
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2;
        const class_range& row = bidi_class_ranges[mid];
        if (cp < row.first) hi = mid;
        else if (cp > row.last) lo = mid + 1;
        else return row.cls;
    }
    return bidi_class::L;
}

// Latin-1 directo: lo mas frecuente no pasa por la busqueda binaria.
inline constexpr std::array<bidi_class, 256> latin1_classes = [] {
    std::array<bidi_class, 256> out{};
    for (char32_t cp = 0; cp < 256; ++cp) out[cp] = search_class(cp);
    return out;
}();

template <class Entry>
constexpr const Entry* find_entry(const Entry* begin, const Entry* end, char32_t cp) noexcept {
    const Entry* it = std::lower_bound(begin, end, cp, [](const Entry& e, char32_t v) { return e.cp < v; });
    return (it != end && it->cp == cp) ? it : nullptr;
}

inline constexpr std::uint32_t npos = 0xFFFFFFFFu;

constexpr std::uint8_t cls(bidi_class c) noexcept { return static_cast<std::uint8_t>(c); }

constexpr bool is_removed_by_x9(bidi_class c) noexcept {
    switch (c) {
        case bidi_class::BN: case bidi_class::LRE: case bidi_class::RLE:
        case bidi_class::LRO: case bidi_class::RLO: case bidi_class::PDF: return true;
        default: return false;
    }
}
constexpr bool is_isolate_initiator(bidi_class c) noexcept {
    return c == bidi_class::LRI || c == bidi_class::RLI || c == bidi_class::FSI;
}
// Neutros e aislamientos (NI de N1/N2).
constexpr bool is_ni(bidi_class c) noexcept {
    switch (c) {
        case bidi_class::B: case bidi_class::S: case bidi_class::WS: case bidi_class::ON:
        case bidi_class::LRI: case bidi_class::RLI: case bidi_class::FSI: case bidi_class::PDI: return true;
        default: return false;
    }
}
// Lo que L1 reinicia antes de un separador o al final de la linea (incluye lo retirado por X9).
constexpr bool is_l1_trailing(bidi_class c) noexcept {
    switch (c) {
        case bidi_class::WS: case bidi_class::LRI: case bidi_class::RLI: case bidi_class::FSI:
        case bidi_class::PDI: case bidi_class::BN: case bidi_class::LRE: case bidi_class::RLE:
        case bidi_class::LRO: case bidi_class::RLO: case bidi_class::PDF: return true;
        default: return false;
    }
}
// Tipo fuerte para N0/N1: L, o R para R, AL, EN y AN; ON si no es fuerte.
constexpr bidi_class strong_for_neutrals(bidi_class c) noexcept {
    switch (c) {
        case bidi_class::L: return bidi_class::L;
        case bidi_class::R: case bidi_class::AL: case bidi_class::EN: case bidi_class::AN: return bidi_class::R;
        default: return bidi_class::ON;
    }
}

}  // namespace detail

// Bidi_Class de un codigo. Fuera de U+0000..U+10FFFF devuelve ON (lo mismo que U+FFFD).
constexpr bidi_class class_of(char32_t cp) noexcept {
    if (cp < 256) return detail::latin1_classes[cp];
    if (cp > 0x10FFFF) return bidi_class::ON;
    return detail::search_class(cp);
}

// Bidi_Mirroring_Glyph (L4): el espejo, o el mismo codigo si no tiene.
constexpr char32_t mirror_of(char32_t cp) noexcept {
    const auto* e = detail::find_entry(std::begin(detail::bidi_mirror_table), std::end(detail::bidi_mirror_table), cp);
    return e ? e->other : cp;
}

// Bidi_Paired_Bracket_Type y, si `pair` no es nulo, Bidi_Paired_Bracket (el mismo codigo si no es parentesis).
constexpr bracket_type bracket_of(char32_t cp, char32_t* pair = nullptr) noexcept {
    const auto* e = detail::find_entry(std::begin(detail::bidi_bracket_table), std::end(detail::bidi_bracket_table), cp);
    if (pair) *pair = e ? e->pair : cp;
    return e ? e->type : bracket_type::none;
}

// Forma canonica de un parentesis para emparejar (BD16): U+2329 -> U+3008, U+232A -> U+3009.
constexpr char32_t bracket_canonical(char32_t cp) noexcept {
    const auto* e = detail::find_entry(std::begin(detail::bidi_bracket_canon), std::end(detail::bidi_bracket_canon), cp);
    return e ? e->other : cp;
}

struct paragraph {
    std::uint32_t begin = 0;  // primer codigo
    std::uint32_t end = 0;    // uno pasado el ultimo (el separador B, si lo hay, es el ultimo)
    std::uint8_t level = 0;   // nivel de incrustacion del parrafo (0 o 1)
};

// Resultado de resolve: niveles tras I2 (sin L1, que es por linea) y los parrafos. Se puede reutilizar entre
// llamadas: el espacio de trabajo conserva su capacidad.
struct bidi_result {
    std::vector<bidi_class> classes;    // Bidi_Class original de cada posicion
    std::vector<std::uint8_t> levels;   // nivel resuelto; removed_level para lo retirado por X9
    std::vector<paragraph> paragraphs;  // en orden, cubren todo el texto

    // Nivel del parrafo que contiene `index` (0 si no hay parrafos).
    std::uint8_t paragraph_level_at(std::size_t index) const noexcept {
        auto it = std::upper_bound(paragraphs.begin(), paragraphs.end(), index,
                                   [](std::size_t v, const paragraph& p) { return v < p.begin; });
        if (it == paragraphs.begin()) return paragraphs.empty() ? 0 : paragraphs.front().level;
        return std::prev(it)->level;
    }

    // Espacio de trabajo interno.
    struct workspace {
        std::vector<std::uint8_t> types;       // tipo actual (bidi_class)
        std::vector<std::uint32_t> match;      // pareja de aislamiento (BD9) o npos
        std::vector<std::uint8_t> embed;       // nivel de incrustacion de X1-X8 (sos/eos no miran lo ya resuelto)
        std::vector<std::uint32_t> stack;      // pila de BD9
        std::vector<std::uint32_t> kept;       // posiciones no retiradas, en orden
        std::vector<std::uint32_t> run_of;     // tramo de nivel de cada posicion no retirada
        std::vector<std::uint32_t> run_start;  // inicio de cada tramo (indice en kept); hay uno de mas al final
        std::vector<std::uint8_t> run_used;
        std::vector<std::uint32_t> seq;        // posiciones de la secuencia en curso
        std::vector<std::uint8_t> seq_types;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> pairs;  // parentesis (apertura, cierre), indices de seq
        std::vector<std::uint8_t> order_levels;  // niveles en orden visual durante L2
        std::vector<std::uint8_t> line;        // niveles de una linea
    } work;
};

namespace detail {

// Pila de estado direccional de X1-X8 (125 niveles + el del parrafo + uno de holgura).
struct status_stack {
    struct entry {
        std::uint8_t level;
        bidi_class override_status;  // ON, L o R
        bool isolate;
    };
    std::array<entry, max_depth + 2> entries{};
    std::size_t depth = 0;

    void push(std::uint8_t level, bidi_class ov, bool isolate) noexcept {
        if (depth < entries.size()) entries[depth++] = entry{level, ov, isolate};
    }
    void pop() noexcept {
        if (depth > 0) --depth;
    }
    const entry& top() const noexcept { return entries[depth > 0 ? depth - 1 : 0]; }
};

class resolver {
public:
    resolver(const char32_t* text, bidi_result& out) noexcept : text_(text), out_(out), w_(out.work) {}

    void run(direction dir) {
        const std::uint32_t n = static_cast<std::uint32_t>(out_.classes.size());
        w_.types.assign(n, 0);
        w_.match.assign(n, npos);
        w_.embed.assign(n, 0);
        out_.levels.assign(n, 0);
        out_.paragraphs.clear();
        for (std::uint32_t i = 0; i < n; ++i) w_.types[i] = cls(out_.classes[i]);
        // P1: parrafos.
        std::uint32_t begin = 0;
        for (std::uint32_t i = 0; i < n; ++i) {
            if (out_.classes[i] == bidi_class::B) {
                paragraph_run(begin, i + 1, dir);
                begin = i + 1;
            }
        }
        if (begin < n) paragraph_run(begin, n, dir);
    }

private:
    bidi_class original(std::uint32_t i) const noexcept { return out_.classes[i]; }
    bidi_class type(std::uint32_t i) const noexcept { return static_cast<bidi_class>(w_.types[i]); }

    // P2/P3 sobre [begin, end): 0, 1, o -1 si no hay fuerte. Salta el contenido de los aislamientos (hasta su PDI,
    // o hasta el final del parrafo si no tiene). Cada posicion la mira solo el aislamiento que la contiene
    // directamente, asi que todas las llamadas juntas son lineales.
    int first_strong_level(std::uint32_t begin, std::uint32_t end) const noexcept {
        for (std::uint32_t i = begin; i < end; ++i) {
            const bidi_class c = original(i);
            if (c == bidi_class::L) return 0;
            if (c == bidi_class::R || c == bidi_class::AL) return 1;
            if (is_isolate_initiator(c)) {
                if (w_.match[i] == npos) return -1;
                i = w_.match[i];
            }
        }
        return -1;
    }

    void paragraph_run(std::uint32_t begin, std::uint32_t end, direction dir) {
        // BD9: parejas de aislamiento dentro del parrafo.
        w_.stack.clear();
        for (std::uint32_t i = begin; i < end; ++i) {
            const bidi_class c = original(i);
            if (is_isolate_initiator(c)) {
                w_.stack.push_back(i);
            } else if (c == bidi_class::PDI && !w_.stack.empty()) {
                const std::uint32_t j = w_.stack.back();
                w_.stack.pop_back();
                w_.match[j] = i;
                w_.match[i] = j;
            }
        }
        std::uint8_t para_level = 0;
        if (dir == direction::rtl) para_level = 1;
        else if (dir == direction::auto_ltr) para_level = first_strong_level(begin, end) == 1 ? 1 : 0;
        out_.paragraphs.push_back(paragraph{begin, end, para_level});
        para_level_ = para_level;
        para_begin_ = begin;
        para_end_ = end;
        explicit_levels();
        std::copy(out_.levels.begin() + begin, out_.levels.begin() + end, w_.embed.begin() + begin);
        resolve_sequences();
        for (std::uint32_t i = begin; i < end; ++i) {
            if (is_removed_by_x9(original(i))) out_.levels[i] = removed_level;
        }
    }

    // X1-X8.
    void explicit_levels() noexcept {
        status_stack st;
        st.push(para_level_, bidi_class::ON, false);
        std::uint32_t overflow_isolates = 0, overflow_embeddings = 0, valid_isolates = 0;
        for (std::uint32_t i = para_begin_; i < para_end_; ++i) {
            const bidi_class c = original(i);
            switch (c) {
                case bidi_class::RLE: case bidi_class::LRE: case bidi_class::RLO: case bidi_class::LRO:
                case bidi_class::RLI: case bidi_class::LRI: case bidi_class::FSI: {
                    const bool isolate = is_isolate_initiator(c);
                    bool rtl = c == bidi_class::RLE || c == bidi_class::RLO || c == bidi_class::RLI;
                    if (c == bidi_class::FSI) {
                        const std::uint32_t stop = w_.match[i] == npos ? para_end_ : w_.match[i];
                        rtl = first_strong_level(i + 1, stop) == 1;
                    }
                    const std::uint8_t cur = st.top().level;
                    out_.levels[i] = cur;
                    if (isolate && st.top().override_status != bidi_class::ON) {
                        w_.types[i] = cls(st.top().override_status);
                    }
                    const unsigned next = rtl ? ((cur + 1u) | 1u) : ((cur + 2u) & ~1u);
                    if (next <= max_depth && overflow_isolates == 0 && overflow_embeddings == 0) {
                        if (isolate) ++valid_isolates;
                        const bidi_class ov = c == bidi_class::LRO ? bidi_class::L
                                            : c == bidi_class::RLO ? bidi_class::R : bidi_class::ON;
                        st.push(static_cast<std::uint8_t>(next), ov, isolate);
                        if (!isolate) out_.levels[i] = static_cast<std::uint8_t>(next);
                    } else if (isolate) {
                        ++overflow_isolates;
                    } else if (overflow_isolates == 0) {
                        ++overflow_embeddings;
                    }
                    break;
                }
                case bidi_class::PDI: {
                    if (overflow_isolates > 0) {
                        --overflow_isolates;
                    } else if (valid_isolates > 0) {
                        overflow_embeddings = 0;
                        while (st.depth > 1 && !st.top().isolate) st.pop();
                        if (st.depth > 1) st.pop();
                        --valid_isolates;
                    }
                    out_.levels[i] = st.top().level;
                    if (st.top().override_status != bidi_class::ON) w_.types[i] = cls(st.top().override_status);
                    break;
                }
                case bidi_class::PDF: {
                    out_.levels[i] = st.top().level;
                    if (overflow_isolates > 0) {
                    } else if (overflow_embeddings > 0) {
                        --overflow_embeddings;
                    } else if (!st.top().isolate && st.depth >= 2) {
                        st.pop();
                    }
                    break;
                }
                case bidi_class::B:
                    out_.levels[i] = para_level_;  // X8
                    break;
                case bidi_class::BN:
                    out_.levels[i] = st.top().level;
                    break;
                default:
                    out_.levels[i] = st.top().level;
                    if (st.top().override_status != bidi_class::ON) w_.types[i] = cls(st.top().override_status);
                    break;
            }
        }
    }

    // X10: tramos de nivel y secuencias aisladas (BD13), y W1-I2 sobre cada secuencia.
    void resolve_sequences() {
        w_.kept.clear();
        for (std::uint32_t i = para_begin_; i < para_end_; ++i) {
            if (!is_removed_by_x9(original(i))) w_.kept.push_back(i);
        }
        const std::uint32_t k = static_cast<std::uint32_t>(w_.kept.size());
        if (k == 0) return;
        if (w_.run_of.size() < out_.classes.size()) w_.run_of.resize(out_.classes.size());
        w_.run_start.clear();
        for (std::uint32_t j = 0; j < k; ++j) {
            if (j == 0 || w_.embed[w_.kept[j]] != w_.embed[w_.kept[j - 1]]) w_.run_start.push_back(j);
            w_.run_of[w_.kept[j]] = static_cast<std::uint32_t>(w_.run_start.size() - 1);
        }
        const std::uint32_t runs = static_cast<std::uint32_t>(w_.run_start.size());
        w_.run_start.push_back(k);
        w_.run_used.assign(runs, 0);
        for (std::uint32_t r = 0; r < runs; ++r) {
            if (w_.run_used[r]) continue;
            w_.seq.clear();
            std::uint32_t cur = r;
            for (;;) {
                w_.run_used[cur] = 1;
                for (std::uint32_t j = w_.run_start[cur]; j < w_.run_start[cur + 1]; ++j) w_.seq.push_back(w_.kept[j]);
                const std::uint32_t last = w_.seq.back();
                if (!is_isolate_initiator(original(last)) || w_.match[last] == npos) break;
                const std::uint32_t pdi = w_.match[last];
                if (pdi >= para_end_ || is_removed_by_x9(original(pdi))) break;
                const std::uint32_t next = w_.run_of[pdi];
                // Invariante: el PDI emparejado abre su tramo y ese tramo no esta usado.
                if (next >= runs || w_.run_used[next] || w_.kept[w_.run_start[next]] != pdi) break;
                cur = next;
            }
            resolve_sequence();
        }
    }

    void resolve_sequence() {
        auto& seq = w_.seq;
        auto& t = w_.seq_types;
        const std::size_t len = seq.size();
        t.resize(len);
        for (std::size_t j = 0; j < len; ++j) t[j] = w_.types[seq[j]];
        const std::uint8_t level = w_.embed[seq[0]];

        // sos y eos (con los niveles de incrustacion, no con los ya resueltos de otras secuencias).
        std::uint8_t prev_level = para_level_;
        for (std::uint32_t i = seq[0]; i > para_begin_;) {
            --i;
            if (!is_removed_by_x9(original(i))) {
                prev_level = w_.embed[i];
                break;
            }
        }
        std::uint8_t next_level = para_level_;
        const std::uint32_t last = seq[len - 1];
        if (!is_isolate_initiator(original(last))) {
            for (std::uint32_t i = last + 1; i < para_end_; ++i) {
                if (!is_removed_by_x9(original(i))) {
                    next_level = w_.embed[i];
                    break;
                }
            }
        }
        const bidi_class sos = (std::max(prev_level, level) & 1) ? bidi_class::R : bidi_class::L;
        const bidi_class eos = (std::max(next_level, level) & 1) ? bidi_class::R : bidi_class::L;
        const auto T = [&](std::size_t j) { return static_cast<bidi_class>(t[j]); };
        const auto set = [&](std::size_t j, bidi_class c) { t[j] = cls(c); };

        // W1: NSM toma el tipo anterior (ON tras aislamiento) o sos.
        bidi_class preceding = sos;
        for (std::size_t j = 0; j < len; ++j) {
            const bidi_class c = T(j);
            if (c == bidi_class::NSM) {
                set(j, preceding);
            } else {
                preceding = (is_isolate_initiator(c) || c == bidi_class::PDI) ? bidi_class::ON : c;
            }
        }
        // W2 y W3.
        bidi_class last_strong = sos;
        for (std::size_t j = 0; j < len; ++j) {
            const bidi_class c = T(j);
            if (c == bidi_class::L || c == bidi_class::R || c == bidi_class::AL) last_strong = c;
            if (c == bidi_class::EN && last_strong == bidi_class::AL) set(j, bidi_class::AN);
        }
        for (std::size_t j = 0; j < len; ++j) {
            if (T(j) == bidi_class::AL) set(j, bidi_class::R);
        }
        // W4.
        for (std::size_t j = 1; j + 1 < len; ++j) {
            const bidi_class c = T(j), a = T(j - 1), b = T(j + 1);
            if (c == bidi_class::ES && a == bidi_class::EN && b == bidi_class::EN) set(j, bidi_class::EN);
            else if (c == bidi_class::CS && a == bidi_class::EN && b == bidi_class::EN) set(j, bidi_class::EN);
            else if (c == bidi_class::CS && a == bidi_class::AN && b == bidi_class::AN) set(j, bidi_class::AN);
        }
        // W5: tramos de ET junto a EN.
        for (std::size_t j = 0; j < len;) {
            if (T(j) != bidi_class::ET) {
                ++j;
                continue;
            }
            std::size_t e = j;
            while (e < len && T(e) == bidi_class::ET) ++e;
            const bool before = j > 0 && T(j - 1) == bidi_class::EN;
            const bool after = e < len && T(e) == bidi_class::EN;
            if (before || after) {
                for (std::size_t x = j; x < e; ++x) set(x, bidi_class::EN);
            }
            j = e;
        }
        // W6.
        for (std::size_t j = 0; j < len; ++j) {
            const bidi_class c = T(j);
            if (c == bidi_class::ES || c == bidi_class::ET || c == bidi_class::CS) set(j, bidi_class::ON);
        }
        // W7.
        last_strong = sos;
        for (std::size_t j = 0; j < len; ++j) {
            const bidi_class c = T(j);
            if (c == bidi_class::L || c == bidi_class::R) last_strong = c;
            else if (c == bidi_class::EN && last_strong == bidi_class::L) set(j, bidi_class::L);
        }
        // N0.
        if (text_) resolve_brackets(sos, level);
        // N1 y N2.
        const bidi_class embedding = (level & 1) ? bidi_class::R : bidi_class::L;
        for (std::size_t j = 0; j < len;) {
            if (!is_ni(T(j))) {
                ++j;
                continue;
            }
            std::size_t e = j;
            while (e < len && is_ni(T(e))) ++e;
            const bidi_class lead = j == 0 ? sos : strong_for_neutrals(T(j - 1));
            const bidi_class trail = e == len ? eos : strong_for_neutrals(T(e));
            const bidi_class r = (lead == trail && lead != bidi_class::ON) ? lead : embedding;
            for (std::size_t x = j; x < e; ++x) set(x, r);
            j = e;
        }
        // I1 y I2.
        for (std::size_t j = 0; j < len; ++j) {
            const bidi_class c = T(j);
            std::uint8_t lv = level;
            if ((level & 1) == 0) {
                if (c == bidi_class::R) lv = static_cast<std::uint8_t>(level + 1);
                else if (c == bidi_class::AN || c == bidi_class::EN) lv = static_cast<std::uint8_t>(level + 2);
            } else if (c == bidi_class::L || c == bidi_class::EN || c == bidi_class::AN) {
                lv = static_cast<std::uint8_t>(level + 1);
            }
            out_.levels[seq[j]] = lv;
            w_.types[seq[j]] = t[j];
        }
    }

    // N0 sobre la secuencia en curso: BD16 y resolucion de cada pareja en orden de apertura.
    void resolve_brackets(bidi_class sos, std::uint8_t level) {
        auto& seq = w_.seq;
        auto& t = w_.seq_types;
        const std::size_t len = seq.size();
        auto& pairs = w_.pairs;
        pairs.clear();
        // BD16: pila de hasta 63 aperturas (cierre esperado canonico, indice en seq).
        std::array<std::pair<char32_t, std::uint32_t>, max_bracket_stack> stack{};
        std::size_t depth = 0;
        for (std::size_t j = 0; j < len; ++j) {
            if (t[j] != cls(bidi_class::ON)) continue;
            char32_t pair = 0;
            const bracket_type bt = bracket_of(text_[seq[j]], &pair);
            if (bt == bracket_type::open) {
                if (depth == max_bracket_stack) break;  // sin sitio: se deja BD16 para el resto de la secuencia
                stack[depth++] = {bracket_canonical(pair), static_cast<std::uint32_t>(j)};
            } else if (bt == bracket_type::close) {
                const char32_t me = bracket_canonical(text_[seq[j]]);
                for (std::size_t d = depth; d > 0; --d) {
                    if (stack[d - 1].first == me) {
                        pairs.emplace_back(stack[d - 1].second, static_cast<std::uint32_t>(j));
                        depth = d - 1;
                        break;
                    }
                }
            }
        }
        if (pairs.empty()) return;
        // Orden por posicion de apertura (O(n log n) tambien con entrada hostil).
        std::sort(pairs.begin(), pairs.end());

        const bidi_class embedding = (level & 1) ? bidi_class::R : bidi_class::L;
        const bidi_class opposite = embedding == bidi_class::L ? bidi_class::R : bidi_class::L;
        // Contexto anterior a la apertura: cursor que avanza (lo anterior a una apertura ya es definitivo).
        std::size_t cursor = 0;
        bidi_class before = sos;
        for (const auto& [open, close] : pairs) {
            bool found_embedding = false, found_opposite = false;
            for (std::uint32_t j = open + 1; j < close; ++j) {
                const bidi_class s = strong_for_neutrals(static_cast<bidi_class>(t[j]));
                if (s == embedding) {
                    found_embedding = true;
                    break;
                }
                if (s == opposite) found_opposite = true;
            }
            for (; cursor < open; ++cursor) {
                const bidi_class s = strong_for_neutrals(static_cast<bidi_class>(t[cursor]));
                if (s != bidi_class::ON) before = s;
            }
            bidi_class result;
            if (found_embedding) result = embedding;
            else if (found_opposite) result = before == opposite ? opposite : embedding;
            else continue;
            t[open] = cls(result);
            t[close] = cls(result);
            for (std::size_t j = open + 1; j < len && original(seq[j]) == bidi_class::NSM; ++j) t[j] = cls(result);
            for (std::size_t j = close + 1; j < len && original(seq[j]) == bidi_class::NSM; ++j) t[j] = cls(result);
        }
    }

    const char32_t* text_;
    bidi_result& out_;
    bidi_result::workspace& w_;
    std::uint8_t para_level_ = 0;
    std::uint32_t para_begin_ = 0;
    std::uint32_t para_end_ = 0;
};

inline status run_resolver(const char32_t* text, direction dir, bidi_result& out) noexcept {
    try {
        resolver(text, out).run(dir);
        return status::ok;
    } catch (...) {
        out.levels.clear();
        out.paragraphs.clear();
        return status::out_of_memory;
    }
}

}  // namespace detail

// Resuelve los niveles (P1-I2) de un texto en codigos Unicode. Los parentesis (N0) se miran en `text`.
inline status resolve(std::span<const char32_t> text, direction dir, bidi_result& out) noexcept {
    if (dir != direction::auto_ltr && dir != direction::ltr && dir != direction::rtl) return status::invalid_argument;
    if (text.size() > max_input_length) return status::too_long;
    try {
        out.classes.resize(text.size());
    } catch (...) {
        return status::out_of_memory;
    }
    for (std::size_t i = 0; i < text.size(); ++i) out.classes[i] = class_of(text[i]);
    return detail::run_resolver(text.data(), dir, out);
}

// Igual, pero con las clases ya dadas (sin parentesis: N0 no empareja nada), como en BidiTest.txt.
inline status resolve_classes(std::span<const bidi_class> classes, direction dir, bidi_result& out) noexcept {
    if (dir != direction::auto_ltr && dir != direction::ltr && dir != direction::rtl) return status::invalid_argument;
    if (classes.size() > max_input_length) return status::too_long;
    for (bidi_class c : classes) {
        if (static_cast<std::size_t>(c) >= bidi_class_count) return status::invalid_argument;
    }
    try {
        out.classes.assign(classes.begin(), classes.end());
    } catch (...) {
        return status::out_of_memory;
    }
    return detail::run_resolver(nullptr, dir, out);
}

// L1 sobre la linea [begin, end) de un texto resuelto: niveles de la linea (out[k] es la posicion begin + k).
inline status line_levels(const bidi_result& r, std::size_t begin, std::size_t end, std::vector<std::uint8_t>& out,
                          removed_policy policy = removed_policy::skip) noexcept {
    const std::size_t n = r.levels.size();
    if (begin > end || end > n || r.classes.size() != n) return status::invalid_argument;
    try {
        out.assign(r.levels.begin() + static_cast<std::ptrdiff_t>(begin),
                   r.levels.begin() + static_cast<std::ptrdiff_t>(end));
    } catch (...) {
        return status::out_of_memory;
    }
    const std::size_t len = end - begin;
    if (len == 0) return status::ok;
    // Parrafo de la primera posicion; se avanza a la vez que la linea.
    const auto first_para = [&]() -> std::size_t {
        auto it = std::upper_bound(r.paragraphs.begin(), r.paragraphs.end(), begin,
                                   [](std::size_t v, const paragraph& p) { return v < p.begin; });
        return it == r.paragraphs.begin() ? 0 : static_cast<std::size_t>(std::prev(it) - r.paragraphs.begin());
    };
    const auto level_of_para = [&](std::size_t pi) -> std::uint8_t {
        return pi < r.paragraphs.size() ? r.paragraphs[pi].level : 0;
    };
    if (policy == removed_policy::keep) {
        // Lo retirado por X9 toma el nivel del caracter anterior de la linea (el del parrafo al principio de la
        // linea o del parrafo). Despues L1 los reinicia como a los espacios.
        std::size_t pi = first_para();
        for (std::size_t k = 0; k < len; ++k) {
            const std::size_t i = begin + k;
            while (pi + 1 < r.paragraphs.size() && i >= r.paragraphs[pi].end) ++pi;
            if (out[k] != removed_level) continue;
            const bool para_start = pi < r.paragraphs.size() && i == r.paragraphs[pi].begin;
            out[k] = (k == 0 || para_start) ? level_of_para(pi) : out[k - 1];
        }
    }
    // L1: lo que precede a un separador (o al final de la linea) vuelve al nivel del parrafo. Los tramos que se
    // reinician no se solapan (el separador no es parte de ninguno), asi que el coste es lineal.
    const auto reset_run_before = [&](std::size_t k, std::uint8_t pl) {
        while (k > 0 && detail::is_l1_trailing(r.classes[begin + k - 1])) {
            --k;
            if (out[k] != removed_level) out[k] = pl;
        }
    };
    std::size_t para = first_para();
    for (std::size_t k = 0; k < len; ++k) {
        const std::size_t i = begin + k;
        while (para + 1 < r.paragraphs.size() && i >= r.paragraphs[para].end) ++para;
        const bidi_class c = r.classes[i];
        if (c == bidi_class::S || c == bidi_class::B) {
            const std::uint8_t pl = level_of_para(para);
            out[k] = pl;
            reset_run_before(k, pl);
        }
    }
    reset_run_before(len, level_of_para(para));
    return status::ok;
}

namespace detail {

inline status reorder_levels(std::span<const std::uint8_t> levels, std::vector<std::uint32_t>& visual,
                             std::vector<std::uint8_t>& lv) noexcept {
    if (levels.size() > max_input_length) return status::too_long;
    visual.clear();
    lv.clear();
    try {
        visual.reserve(levels.size());
        lv.reserve(levels.size());
    } catch (...) {
        return status::out_of_memory;
    }
    std::uint8_t highest = 0, lowest_odd = 0xFF;
    for (std::size_t i = 0; i < levels.size(); ++i) {
        const std::uint8_t l = levels[i];
        if (l == removed_level) continue;
        visual.push_back(static_cast<std::uint32_t>(i));
        lv.push_back(l);
        highest = std::max(highest, l);
        if ((l & 1) && l < lowest_odd) lowest_odd = l;
    }
    if (lowest_odd == 0xFF) return status::ok;
    // Del nivel mas alto al impar mas bajo: se invierte cada tramo con nivel >= el actual. Niveles <= 127, asi
    // que el coste es como mucho 127 pasadas lineales.
    const std::size_t m = visual.size();
    for (unsigned level = highest; level >= lowest_odd; --level) {
        for (std::size_t j = 0; j < m;) {
            if (lv[j] < level) {
                ++j;
                continue;
            }
            std::size_t e = j;
            while (e < m && lv[e] >= level) ++e;
            std::reverse(visual.begin() + static_cast<std::ptrdiff_t>(j), visual.begin() + static_cast<std::ptrdiff_t>(e));
            std::reverse(lv.begin() + static_cast<std::ptrdiff_t>(j), lv.begin() + static_cast<std::ptrdiff_t>(e));
            j = e;
        }
    }
    return status::ok;
}

}  // namespace detail

// L2: orden visual de izquierda a derecha de unos niveles de linea. Las entradas con removed_level no aparecen.
// `visual` recibe indices relativos (0 .. levels.size()-1).
inline status reorder_levels(std::span<const std::uint8_t> levels, std::vector<std::uint32_t>& visual) noexcept {
    std::vector<std::uint8_t> scratch;
    return detail::reorder_levels(levels, visual, scratch);
}

// L1 + L2 de la linea [begin, end): `visual` recibe posiciones absolutas del texto, de izquierda a derecha.
inline status reorder_line(bidi_result& r, std::size_t begin, std::size_t end, std::vector<std::uint32_t>& visual,
                           removed_policy policy = removed_policy::skip) noexcept {
    status s = line_levels(r, begin, end, r.work.line, policy);
    if (s != status::ok) return s;
    s = detail::reorder_levels(r.work.line, visual, r.work.order_levels);
    if (s != status::ok) return s;
    for (auto& v : visual) v += static_cast<std::uint32_t>(begin);
    return status::ok;
}

}  // namespace aether::rendering::text::bidi
