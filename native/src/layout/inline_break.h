#pragma once
// P0-06: pure long-text breaking helpers (no engine types, no host calls of their own).
//
//  * policy_from_bits: the effective flags of `word-break` + `overflow-wrap` (BoxStyleSnapshot::text_break_bits()).
//  * cluster_ends: UAX #29 extended grapheme clusters over strictly decoded UTF-8; every maximal malformed
//    subsequence is ONE cluster, so a piece handed to a host never ends inside a code point.
//  * fit_prefix: the largest cluster prefix whose measured width is <= a limit. Generic over ANY measure
//    callable `width(std::string_view) -> float-convertible` and an optional call budget (P0-07 text-overflow
//    reuses it with limit = line width - ellipsis width).
//  * widest_cluster: min-content of a breakable unit (max over the distinct clusters, memoised per pass).
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace aether::text_break {

// ---- policy -------------------------------------------------------------------------------------------------
// bits 0-1 word-break: 0 normal, 1 break-all, 2 keep-all, 3 break-word; bits 2-3 overflow-wrap: 0 normal,
// 1 break-word, 2 anywhere.
struct policy {
    bool all_opportunity = false; // a break between any two clusters, the unit fills the current line (break-all)
    bool emergency = false;       // the unit moves to a fresh line first, is broken only when it still does not fit
    bool min_breaks = false;      // min-content of the unit is its widest cluster
    bool keep_all = false;        // P0-06b: word-break:keep-all; changes only the UAX #14 opportunities (never active()/min_breaks)
    constexpr bool active() const noexcept { return all_opportunity || emergency; }
};
constexpr policy policy_from_bits(uint8_t bits) noexcept {
    const unsigned word_break = bits & 3u, overflow_wrap = (bits >> 2) & 3u;
    policy out;
    out.all_opportunity = word_break == 1;
    out.emergency = overflow_wrap == 1 || overflow_wrap == 2 || word_break == 3;
    out.min_breaks = word_break == 1 || word_break == 3 || overflow_wrap == 2;
    out.keep_all = word_break == 2;
    return out;
}

// ---- clusters -----------------------------------------------------------------------------------------------
// Replaces `ends` with the exclusive end offset of every cluster of `text` (ends.back() == text.size()).
void cluster_ends(std::string_view text, std::vector<uint32_t>& ends);

// ---- budget -------------------------------------------------------------------------------------------------
// One per resolver invocation (one paragraph, one pass). Past the budget nothing calls the host: estimates from
// the average advance are used instead, so a pathological token degrades and never fails layout. Placement and
// the height probe run the same sequence of calls and therefore exhaust the budget at the same point.
struct break_budget {
    int64_t calls = 8192;
    int64_t pieces = 16384;
    bool take_call() noexcept { if (calls <= 0) return false; --calls; return true; }
    bool take_piece() noexcept { if (pieces <= 0) return false; --pieces; return true; }
};

// Memo of cluster widths keyed by (style identity, cluster bytes); lives as long as one pass.
class cluster_cache {
    std::unordered_map<std::string, float> widths_;
public:
    static std::string key(uint64_t style_key, std::string_view cluster) {
        std::string out(reinterpret_cast<const char*>(&style_key), sizeof style_key);
        out.append(cluster);
        return out;
    }
    const float* find(const std::string& k) const {
        const auto it = widths_.find(k);
        return it == widths_.end() ? nullptr : &it->second;
    }
    void store(std::string k, float width) { widths_.emplace(std::move(k), width); }
    size_t size() const noexcept { return widths_.size(); }
};

// ---- fit_prefix ---------------------------------------------------------------------------------------------
struct fit_result {
    size_t clusters = 0;   // 0 == not even the first cluster fits
    float width = 0.f;
    bool estimated = false; // true when the budget forced an estimate (width = clusters * average advance)
};

// Largest k >= 0 with measure(text[start(first) .. ends[first+k-1]]) <= limit. `ends` are the cluster ends of
// `text` (see cluster_ends); `first` is the index of the first cluster of the piece. The substring is always
// measured from the PIECE start. `avg_advance` (> 0) seeds the search (width of the remaining text divided by
// its cluster count); 0 means unknown. Calls: 2-3 for near uniform text, at most about 2*log2(n)+2.
// Non-monotone widths (kerning) are tolerated: the result is a locally valid boundary.
template<class Measure>
fit_result fit_prefix(Measure&& measure, std::string_view text, std::span<const uint32_t> ends, size_t first,
                      float limit, float avg_advance, break_budget* budget = nullptr) {
    if (first >= ends.size()) return {};
    const size_t n = ends.size() - first;
    const size_t start = first ? ends[first - 1] : 0;
    const auto prefix = [&](size_t k) { return text.substr(start, ends[first + k - 1] - start); };
    const auto estimate = [&]() {
        if (!(avg_advance > 0.f)) return fit_result{n, 0.f, true};
        const double guess = std::floor(static_cast<double>(limit) / avg_advance);
        const size_t k = guess <= 0 ? 0 : guess >= static_cast<double>(n) ? n : static_cast<size_t>(guess);
        return fit_result{k, static_cast<float>(k) * avg_advance, true};
    };
    size_t lo = 0, hi = n + 1; // lo fits (0 trivially), hi does not (n + 1 = sentinel)
    float lo_width = 0.f;
    bool exhausted = false;
    const auto fits = [&](size_t k) {
        if (budget && !budget->take_call()) { exhausted = true; return false; }
        const float w = static_cast<float>(measure(prefix(k)));
        if (w <= limit) { lo = k; lo_width = w; return true; }
        hi = k;
        return false;
    };
    const double guess = avg_advance > 0.f ? std::floor(static_cast<double>(limit) / avg_advance) : 1.0;
    const size_t k0 = guess < 1 ? 1 : guess >= static_cast<double>(n) ? n : static_cast<size_t>(guess);
    const auto finish = [&]() {
        if (exhausted) { if (lo > 0) return fit_result{lo, lo_width, false}; return estimate(); }
        return fit_result{lo, lo_width, false};
    };
    if (fits(k0)) {
        for (size_t step = 1; !exhausted && lo < n;) {
            const size_t candidate = std::min(n, lo + step);
            if (!fits(candidate)) break;
            step *= 2;
        }
    } else if (!exhausted) {
        for (size_t step = 1; !exhausted && hi > 1;) {
            const size_t candidate = hi > step ? hi - step : 1;
            if (fits(candidate)) break;
            if (candidate == 1) break;
            step *= 2;
        }
    }
    while (!exhausted && hi - lo > 1) fits(lo + (hi - lo) / 2);
    return finish();
}
// Convenience: cluster the text itself (no host calls), then fit from its first cluster.
template<class Measure>
fit_result fit_prefix(Measure&& measure, std::string_view text, float limit, float avg_advance,
                      break_budget* budget = nullptr) {
    std::vector<uint32_t> ends;
    cluster_ends(text, ends);
    return fit_prefix(std::forward<Measure>(measure), text, std::span<const uint32_t>(ends), 0, limit, avg_advance, budget);
}

// ---- widest_cluster -----------------------------------------------------------------------------------------
// Max width over the DISTINCT clusters of text[0, ends.back()) (at most `distinct_cap` of them, ASCII text has at
// most 95). Each distinct cluster is measured once per pass through `cache`; calls count against the budget and
// clusters beyond it are skipped. `fallback` is returned when nothing could be measured.
template<class Measure>
float widest_cluster(Measure&& measure, std::string_view text, std::span<const uint32_t> ends, cluster_cache& cache,
                     uint64_t style_key, break_budget* budget, float fallback, size_t distinct_cap = 256) {
    std::unordered_set<std::string_view> seen;
    float widest = 0.f;
    bool any = false;
    size_t begin = 0;
    for (const uint32_t end : ends) {
        const std::string_view cluster = text.substr(begin, end - begin);
        begin = end;
        if (!seen.insert(cluster).second) continue;
        if (seen.size() > distinct_cap) break;
        std::string key = cluster_cache::key(style_key, cluster);
        if (const float* known = cache.find(key)) { widest = std::max(widest, *known); any = true; continue; }
        if (budget && !budget->take_call()) continue;
        const float w = static_cast<float>(measure(cluster));
        cache.store(std::move(key), w);
        widest = std::max(widest, w);
        any = true;
    }
    return any ? widest : fallback;
}

} // namespace aether::text_break
