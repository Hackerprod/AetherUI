// P0-04: CSS grid style values (CSS Grid Layout 1). Header-only on purpose: every target that links the style runtime
// can use these types without a new translation unit.
//
// The grid properties do not fit the flat aether_computed_style_t (variable-length track lists), so they live in ONE
// immutable sidecar value, `std::shared_ptr<const grid_style_s>` (null == every property at its initial value), that
// travels exactly like the intrinsic-keyword sidecar: measure_state_s -> FrozenMeasures -> MeasuresReadView.
//
// Parse contract (property registry): `grid_parse_*` run twice. At compile time without a node (validation: the
// declaration is dropped when the grammar is not supported) and at apply time with the node's length resolver (em, rem,
// viewport units and dpi scale are computed to px once; percentages stay symbolic until layout has a basis).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace aether::css {

// Hard limits shared by the parser (reject) and the layout (clamp).
inline constexpr uint32_t grid_max_tracks = 1000;      // explicit tracks after repeat expansion, and implicit tracks per axis
inline constexpr int32_t grid_max_line = 1000;         // |line| in a placement is clamped to this
inline constexpr double grid_max_breadth = 1.0e9;      // |px| and fr factors above this are rejected at parse

enum class grid_breadth_kind : uint8_t { auto_, px, percent, fr, min_content, max_content };
struct grid_breadth {
    grid_breadth_kind kind = grid_breadth_kind::auto_;
    float value = 0.f;   // px = computed physical px, percent = 0..N, fr = factor >= 0
    friend bool operator==(const grid_breadth&, const grid_breadth&) = default;
};
// auto = {auto,auto}; 120px = {px,px}; 1fr = {auto,fr}; minmax(a,b) = {a,b}; min-content = {min,min}; max-content = {max,max}.
struct grid_track_size {
    grid_breadth min, max;
    friend bool operator==(const grid_track_size&, const grid_track_size&) = default;
};
enum class grid_repeat_kind : uint8_t { none, count, auto_fill, auto_fit };
struct grid_track_group {
    grid_repeat_kind repeat = grid_repeat_kind::none;
    uint32_t count = 1;                       // repeat(N, ...) only
    std::vector<grid_track_size> tracks;
    friend bool operator==(const grid_track_group&, const grid_track_group&) = default;
};
struct grid_track_list {
    std::vector<grid_track_group> groups;     // empty == none
    bool empty() const noexcept { return groups.empty(); }
    friend bool operator==(const grid_track_list&, const grid_track_list&) = default;
};
enum class grid_line_kind : uint8_t { auto_, line, span };
struct grid_line {
    grid_line_kind kind = grid_line_kind::auto_;
    int32_t value = 0;                        // line != 0 (negative counts from the end); span >= 1
    friend bool operator==(const grid_line&, const grid_line&) = default;
};
// Alignment keywords folded to the grid-relevant set (left-to-right, horizontal-tb): flex-start/self-start/left/baseline
// are `start`, flex-end/self-end/right are `end`. `normal` and `stretch` stay distinct (replaced items, content
// distribution), `auto_` is only valid for justify-self.
enum class grid_align : uint8_t { normal, stretch, start, end, center, space_between, space_around, space_evenly, auto_ };

enum : uint8_t { grid_flow_column = 1, grid_flow_dense = 2 };

struct grid_style_s {
    grid_track_list columns, rows;                              // grid-template-columns / -rows
    std::vector<grid_track_size> auto_columns, auto_rows;       // grid-auto-columns / -rows (empty == one `auto`)
    uint8_t auto_flow = 0;                                      // grid_flow_* bits
    grid_line col_start, col_end, row_start, row_end;           // item placement (read on a grid item)
    grid_align justify_items = grid_align::normal;
    grid_align justify_self = grid_align::auto_;
    grid_align justify_content = grid_align::normal;            // shadow of the flex property: `normal` vs authored `flex-start`
    grid_align align_content = grid_align::normal;
    friend bool operator==(const grid_style_s&, const grid_style_s&) = default;
};
using grid_style_ref = std::shared_ptr<const grid_style_s>;
inline bool grid_style_equal(const grid_style_ref& a, const grid_style_ref& b) {
    if (a == b) return true;
    static const grid_style_s defaults;
    return (a ? *a : defaults) == (b ? *b : defaults);
}

// ── parser ────────────────────────────────────────────────────────────────────────────────────────────────────────
// Length/percentage resolver: converts one token (`12px`, `7.5rem`, `50%`, `0`) to a breadth of kind px or percent.
// Returns false for anything that is not a non-negative <length-percentage> the caller supports (calc(), min(), ...).
using grid_length_fn = std::function<bool(const std::string& token, grid_breadth& out)>;

namespace grid_detail {
inline std::string lower(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
inline bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
inline std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && is_space(s[b])) ++b;
    while (e > b && is_space(s[e - 1])) --e;
    return s.substr(b, e - b);
}
// Splits at depth 0 on whitespace (sep == 0) or on `sep`. Unbalanced parentheses/brackets fail. Empty parts are dropped
// for whitespace and rejected for an explicit separator.
inline bool split_top(const std::string& text, char sep, std::vector<std::string>& out) {
    out.clear();
    int depth = 0;
    std::string current;
    const auto flush = [&]() -> bool {
        const auto part = trim(current);
        current.clear();
        if (part.empty()) return sep == 0;
        out.push_back(part);
        return true;
    };
    for (char c : text) {
        if (c == '(' || c == '[') ++depth;
        else if (c == ')' || c == ']') { if (--depth < 0) return false; }
        if (depth == 0 && ((sep == 0 && is_space(c)) || (sep != 0 && c == sep))) {
            if (!flush()) return false;
            continue;
        }
        current.push_back(c);
    }
    if (depth != 0) return false;
    if (!flush()) return false;
    return true;
}
inline bool parse_number(const std::string& t, double& value) {
    if (t.empty()) return false;
    size_t i = 0;
    if (t[i] == '+' || t[i] == '-') ++i;
    bool digits = false, dot = false;
    for (size_t j = i; j < t.size(); ++j) {
        const char c = t[j];
        if (c >= '0' && c <= '9') digits = true;
        else if (c == '.' && !dot) dot = true;
        else if ((c == 'e' || c == 'E') && digits && j + 1 < t.size()) {
            size_t k = j + 1;
            if (t[k] == '+' || t[k] == '-') ++k;
            if (k >= t.size()) return false;
            for (; k < t.size(); ++k) if (t[k] < '0' || t[k] > '9') return false;
            break;
        } else return false;
    }
    if (!digits) return false;
    char* end = nullptr;
    value = std::strtod(t.c_str(), &end);
    return end && *end == 0 && std::isfinite(value);
}
inline bool parse_integer(const std::string& t, int64_t& value) {
    if (t.empty()) return false;
    size_t i = 0;
    const bool negative = t[0] == '-';
    if (t[0] == '+' || t[0] == '-') ++i;
    if (i == t.size()) return false;
    int64_t magnitude = 0;
    for (; i < t.size(); ++i) {
        if (t[i] < '0' || t[i] > '9') return false;
        magnitude = std::min<int64_t>(magnitude * 10 + (t[i] - '0'), int64_t{1} << 40);
    }
    value = negative ? -magnitude : magnitude;
    return true;
}
inline bool parse_flex(const std::string& t, float& out) {
    if (t.size() < 3 || t.compare(t.size() - 2, 2, "fr") != 0) return false;
    double v = 0;
    if (!parse_number(t.substr(0, t.size() - 2), v) || v < 0 || v > grid_max_breadth) return false;
    out = static_cast<float>(v);
    return true;
}
inline bool breadth_fixed(const grid_breadth& b) { return b.kind == grid_breadth_kind::px || b.kind == grid_breadth_kind::percent; }
inline bool parse_breadth(const std::string& t, const grid_length_fn& len, bool allow_fr, grid_breadth& out) {
    if (t == "auto") { out = {grid_breadth_kind::auto_, 0.f}; return true; }
    if (t == "min-content") { out = {grid_breadth_kind::min_content, 0.f}; return true; }
    if (t == "max-content") { out = {grid_breadth_kind::max_content, 0.f}; return true; }
    float fr = 0;
    if (parse_flex(t, fr)) {
        if (!allow_fr) return false;
        out = {grid_breadth_kind::fr, fr};
        return true;
    }
    if (t.find('(') != std::string::npos || t.find('[') != std::string::npos) return false;   // calc()/min()/fit-content()/[names]
    if (!len || !len(t, out)) return false;
    if (!std::isfinite(out.value) || out.value < 0.f || out.value > grid_max_breadth) return false;
    return out.kind == grid_breadth_kind::px || out.kind == grid_breadth_kind::percent;
}
// One <track-size>. `fixed` reports the <fixed-size> production (required inside and around an auto repeat).
inline bool parse_track_size(const std::string& t, const grid_length_fn& len, grid_track_size& out, bool& fixed) {
    if (t.rfind("minmax(", 0) == 0 && t.back() == ')') {
        std::vector<std::string> args;
        if (!split_top(t.substr(7, t.size() - 8), ',', args) || args.size() != 2) return false;
        for (auto& a : args) a = trim(a);
        grid_breadth min, max;
        if (!parse_breadth(args[0], len, false, min) || !parse_breadth(args[1], len, true, max)) return false;
        out = {min, max};
        fixed = breadth_fixed(min) || breadth_fixed(max);
        return true;
    }
    grid_breadth b;
    if (!parse_breadth(t, len, true, b)) return false;
    if (b.kind == grid_breadth_kind::fr) out = {{grid_breadth_kind::auto_, 0.f}, b};
    else out = {b, b};
    fixed = breadth_fixed(b);
    return true;
}
inline bool parse_track_sizes(const std::vector<std::string>& tokens, const grid_length_fn& len,
                              std::vector<grid_track_size>& out, bool& all_fixed) {
    out.clear();
    all_fixed = true;
    for (const auto& token : tokens) {
        grid_track_size size;
        bool fixed = false;
        if (!parse_track_size(token, len, size, fixed)) return false;
        all_fixed = all_fixed && fixed;
        out.push_back(size);
    }
    return !out.empty();
}
} // namespace grid_detail

// grid-template-columns / -rows (`none` accepted) and, with allow_repeat == false, grid-auto-columns / -rows.
inline bool grid_parse_track_list(const std::string& source, const grid_length_fn& len, bool allow_none_and_repeat,
                                  grid_track_list& out) {
    using namespace grid_detail;
    out = {};
    const auto text = lower(trim(source));
    if (text.empty()) return false;
    if (text == "none") return allow_none_and_repeat;
    std::vector<std::string> tokens;
    if (!split_top(text, 0, tokens) || tokens.empty()) return false;
    bool auto_repeat = false, all_fixed = true;
    uint64_t total = 0;
    grid_track_group singles;
    const auto flush_singles = [&]() {
        if (!singles.tracks.empty()) out.groups.push_back(std::move(singles));
        singles = {};
    };
    for (const auto& token : tokens) {
        if (token.rfind("repeat(", 0) == 0) {
            if (!allow_none_and_repeat || token.back() != ')') return false;
            std::vector<std::string> args;
            if (!split_top(token.substr(7, token.size() - 8), ',', args) || args.size() != 2) return false;
            grid_track_group group;
            const auto count = trim(args[0]);
            if (count == "auto-fill" || count == "auto-fit") {
                if (auto_repeat) return false;
                auto_repeat = true;
                group.repeat = count == "auto-fill" ? grid_repeat_kind::auto_fill : grid_repeat_kind::auto_fit;
            } else {
                int64_t n = 0;
                if (!parse_integer(count, n) || n < 1 || n > grid_max_tracks) return false;
                group.repeat = grid_repeat_kind::count;
                group.count = static_cast<uint32_t>(n);
            }
            std::vector<std::string> inner;
            if (!split_top(trim(args[1]), 0, inner)) return false;
            bool inner_fixed = true;
            if (!parse_track_sizes(inner, len, group.tracks, inner_fixed)) return false;
            if (group.repeat != grid_repeat_kind::count && !inner_fixed) return false;
            total += static_cast<uint64_t>(group.count) * group.tracks.size();
            if (total > grid_max_tracks) return false;
            flush_singles();
            out.groups.push_back(std::move(group));
            continue;
        }
        grid_track_size size;
        bool fixed = false;
        if (!parse_track_size(token, len, size, fixed)) return false;
        all_fixed = all_fixed && fixed;
        singles.tracks.push_back(size);
        if (++total > grid_max_tracks) return false;
    }
    flush_singles();
    if (auto_repeat && !all_fixed) return false;
    return true;
}

// grid-auto-columns / grid-auto-rows: one or more <track-size> (no repeat()).
inline bool grid_parse_auto_tracks(const std::string& source, const grid_length_fn& len, std::vector<grid_track_size>& out) {
    using namespace grid_detail;
    out.clear();
    const auto text = lower(trim(source));
    if (text.empty()) return false;
    std::vector<std::string> tokens;
    if (!split_top(text, 0, tokens) || tokens.empty() || tokens.size() > grid_max_tracks) return false;
    bool all_fixed = true;
    return parse_track_sizes(tokens, len, out, all_fixed);
}

// grid-auto-flow: row | column | [row | column] || dense, canonicalised to a flag set.
inline bool grid_parse_auto_flow(const std::string& source, uint8_t& flow) {
    using namespace grid_detail;
    const auto text = lower(trim(source));
    std::vector<std::string> tokens;
    if (!split_top(text, 0, tokens) || tokens.empty() || tokens.size() > 2) return false;
    bool row = false, column = false, dense = false;
    for (const auto& t : tokens) {
        if (t == "row" && !row && !column) row = true;
        else if (t == "column" && !row && !column) column = true;
        else if (t == "dense" && !dense) dense = true;
        else return false;
    }
    flow = static_cast<uint8_t>((column ? grid_flow_column : 0) | (dense ? grid_flow_dense : 0));
    return true;
}
inline std::string grid_auto_flow_text(uint8_t flow) {
    return std::string((flow & grid_flow_column) ? "column" : "row") + ((flow & grid_flow_dense) ? " dense" : "");
}

// <grid-line>: auto | <integer> | span && <integer>? (custom identifiers / named lines are not supported).
inline bool grid_parse_line(const std::string& source, grid_line& out) {
    using namespace grid_detail;
    const auto text = lower(trim(source));
    std::vector<std::string> tokens;
    if (!split_top(text, 0, tokens) || tokens.empty() || tokens.size() > 2) return false;
    if (tokens.size() == 1 && tokens[0] == "auto") { out = {}; return true; }
    int64_t n = 0;
    if (tokens.size() == 1) {
        if (tokens[0] == "span") { out = {grid_line_kind::span, 1}; return true; }
        if (!parse_integer(tokens[0], n) || n == 0) return false;
        out = {grid_line_kind::line, static_cast<int32_t>(std::clamp<int64_t>(n, -grid_max_line, grid_max_line))};
        return true;
    }
    const bool span_first = tokens[0] == "span";
    if (!span_first && tokens[1] != "span") return false;
    if (!parse_integer(tokens[span_first ? 1 : 0], n) || n < 1) return false;
    out = {grid_line_kind::span, static_cast<int32_t>(std::min<int64_t>(n, grid_max_tracks))};
    return true;
}
inline std::string grid_line_text(const grid_line& line) {
    switch (line.kind) {
    case grid_line_kind::auto_: return "auto";
    case grid_line_kind::span: return "span " + std::to_string(line.value);
    default: return std::to_string(line.value);
    }
}

// justify-items / justify-self / align-content / justify-content keywords. allow_auto: justify-self. allow_space:
// content-distribution values. The returned alignment is the folded grid meaning (see grid_align).
inline bool grid_parse_align(const std::string& source, bool allow_auto, bool allow_space, grid_align& out) {
    using namespace grid_detail;
    const auto t = lower(trim(source));
    struct entry { const char* name; grid_align value; bool space; };
    static const entry table[] = {
        {"normal", grid_align::normal, false}, {"stretch", grid_align::stretch, false},
        {"start", grid_align::start, false}, {"flex-start", grid_align::start, false}, {"self-start", grid_align::start, false},
        {"left", grid_align::start, false}, {"baseline", grid_align::start, false}, {"first baseline", grid_align::start, false},
        {"end", grid_align::end, false}, {"flex-end", grid_align::end, false}, {"self-end", grid_align::end, false},
        {"right", grid_align::end, false}, {"center", grid_align::center, false},
        {"space-between", grid_align::space_between, true}, {"space-around", grid_align::space_around, true},
        {"space-evenly", grid_align::space_evenly, true},
    };
    if (allow_auto && t == "auto") { out = grid_align::auto_; return true; }
    for (const auto& e : table) {
        if (t != e.name) continue;
        if (e.space && !allow_space) return false;
        out = e.value;
        return true;
    }
    return false;
}

} // namespace aether::css
