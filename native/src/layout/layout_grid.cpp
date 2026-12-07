/* ── CSS Grid Layout 1 (P0-04): placement (8.5), track sizing (12), alignment (10/11) ─────────────────────────────
   Scope: block-level grid containers with explicit tracks (px, %, fr, auto, min/max-content, minmax(), repeat()),
   implicit tracks (grid-auto-*), line/span placement in row or column flow (sparse and dense), gaps, item alignment,
   auto margins, content distribution. Not supported (dropped at parse or ignored): named lines/areas, subgrid,
   masonry, inline-grid, fit-content(), baseline alignment, rtl/vertical writing modes.
   Items are laid out directly at their final position; the only second pass is the row-content measurement of items
   whose row needs their height (auto rows), memoised per (item, width) in the layout result. */
#include "layout_internal.h"
#include "../css/grid_style.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <numeric>
#include <optional>
#include <tuple>
#include <vector>

using namespace aether::css;

namespace {

constexpr float kInf = std::numeric_limits<float>::infinity();
constexpr float kMaxTrackPx = 1.0e7f;   // any single used track size or gap is clamped to this
constexpr int kMaxTracks = 5000;        // implicit tracks per axis (explicit lists are capped at 1000 by the parser)
constexpr int kMaxSpan = 256;           // spans above this are clamped (cost of the occupancy scan)

float clamp_px(float v) {
    if (!std::isfinite(v)) return v > 0 ? kMaxTrackPx : 0.f;
    return std::clamp(v, 0.f, kMaxTrackPx);
}

struct axis_request_s { bool definite = false; int start = 0; int span = 1; };

// CSS Grid 8.3 / 8.5: resolve one axis of a placement. Lines are 1-based, negative lines count from the end of the
// explicit grid; the result `start` is a 0-based track index relative to the explicit grid start (it can be negative).
axis_request_s resolve_axis_request(grid_line start, grid_line end, int explicit_count) {
    if (start.kind == grid_line_kind::span && end.kind == grid_line_kind::span) end = {};   // two spans: the end one is dropped
    const auto position = [&](const grid_line& line) { return line.value > 0 ? line.value - 1 : explicit_count + line.value + 1; };
    const auto span_of = [](const grid_line& line) { return std::clamp(line.value, 1, kMaxSpan); };
    axis_request_s r;
    const bool s_line = start.kind == grid_line_kind::line, e_line = end.kind == grid_line_kind::line;
    if (s_line && e_line) {
        int s = position(start), e = position(end);
        if (e < s) std::swap(s, e);
        r = {true, s, std::clamp(e == s ? 1 : e - s, 1, kMaxSpan)};
    } else if (s_line) {
        r = {true, position(start), end.kind == grid_line_kind::span ? span_of(end) : 1};
    } else if (e_line) {
        const int span = start.kind == grid_line_kind::span ? span_of(start) : 1;
        r = {true, position(end) - span, span};
    } else {
        r = {false, 0, start.kind == grid_line_kind::span ? span_of(start) : end.kind == grid_line_kind::span ? span_of(end) : 1};
    }
    return r;
}

struct track_s {
    grid_track_size def;          // percentages already resolved to px (definite space) or auto (indefinite)
    float base = 0.f, limit = 0.f, flex = 0.f;
    bool collapsed = false;       // auto-fit repetitions without items (04c)
    bool auto_repeat = false;     // belongs to an auto-fill/auto-fit repetition
};
enum { kMinContent = 0, kMaxContent = 1, kMinimum = 2 };

struct item_s {
    aether_node_s* node = nullptr;
    BoxStyleSnapshot style;
    grid_style_ref grid;
    axis_request_s request[2];           // 0 = column, 1 = row
    int start[2] = {0, 0}, span[2] = {1, 1};
    bool placed = false;
    // Contributions per axis: min-content, max-content, minimum (margin box). NaN = not measured yet.
    float contribution[2][3] = {{NAN, NAN, NAN}, {NAN, NAN, NAN}};
};

enum class constraint_e { definite, min_content, max_content };

grid_breadth resolve_breadth(grid_breadth b, float space) {
    if (b.kind == grid_breadth_kind::percent) {
        if (std::isfinite(space)) return {grid_breadth_kind::px, clamp_px(b.value * space / 100.f)};
        return {grid_breadth_kind::auto_, 0.f};
    }
    if (b.kind == grid_breadth_kind::px) b.value = clamp_px(b.value);
    return b;
}
track_s make_track(const grid_track_size& def, float space) {
    track_s t;
    t.def = {resolve_breadth(def.min, space), resolve_breadth(def.max, space)};
    if (t.def.min.kind == grid_breadth_kind::fr) t.def.min = {grid_breadth_kind::auto_, 0.f};   // never produced by the parser
    return t;
}

// Size of a repeated track for the auto-repeat count (CSS Grid 7.2.3.2): its max function when definite (floored by a
// definite min), else its min function.
float repeat_track_size(const grid_track_size& def, float space) {
    const auto lo = resolve_breadth(def.min, space), hi = resolve_breadth(def.max, space);
    const bool lo_fixed = lo.kind == grid_breadth_kind::px, hi_fixed = hi.kind == grid_breadth_kind::px;
    if (hi_fixed) return lo_fixed ? std::max(lo.value, hi.value) : hi.value;
    return lo_fixed ? lo.value : 0.f;
}

struct expanded_template_s {
    std::vector<track_s> tracks;
    size_t repeat_first = 0, repeat_count = 0;   // the auto-repeat region (tracks), count in tracks
    bool auto_fit = false;
};
expanded_template_s expand_template(const grid_track_list& list, float space, float gap) {
    expanded_template_s out;
    const grid_track_group* auto_group = nullptr;
    double outside_sum = 0.0;
    size_t outside_count = 0;
    for (const auto& group : list.groups) {
        if (group.repeat == grid_repeat_kind::auto_fill || group.repeat == grid_repeat_kind::auto_fit) { auto_group = &group; continue; }
        const size_t times = group.repeat == grid_repeat_kind::count ? group.count : 1;
        outside_count += times * group.tracks.size();
        for (const auto& t : group.tracks) outside_sum += double(repeat_track_size(t, space)) * double(times);
    }
    size_t repetitions = 1;
    if (auto_group && std::isfinite(space) && !auto_group->tracks.empty()) {
        double repeat_sum = 0.0;
        for (const auto& t : auto_group->tracks) repeat_sum += repeat_track_size(t, space);
        const double m = double(auto_group->tracks.size());
        const double unit = repeat_sum + m * gap;
        const double room = double(space) - outside_sum - (outside_count > 0 ? double(outside_count - 1) * gap : -double(gap));
        // k * (sum + m*gap) <= space - outside - (outside_count - 1) * gap; zero-size repetitions cannot overflow: cap them.
        double k = unit > 1e-6 ? std::floor((room + 1e-4) / unit) : double(kMaxTracks);
        if (outside_count == 0) k = unit > 1e-6 ? std::floor((double(space) + gap + 1e-4) / unit) : double(kMaxTracks);
        repetitions = static_cast<size_t>(std::clamp(k, 1.0, double(std::max<size_t>(1, 1000 / auto_group->tracks.size()))));
    }
    for (const auto& group : list.groups) {
        const bool is_auto = group.repeat == grid_repeat_kind::auto_fill || group.repeat == grid_repeat_kind::auto_fit;
        const size_t times = is_auto ? repetitions : group.repeat == grid_repeat_kind::count ? group.count : 1;
        if (is_auto) { out.repeat_first = out.tracks.size(); out.repeat_count = times * group.tracks.size(); out.auto_fit = group.repeat == grid_repeat_kind::auto_fit; }
        for (size_t i = 0; i < times && out.tracks.size() < 1000; ++i)
            for (const auto& t : group.tracks) {
                out.tracks.push_back(make_track(t, space));
                out.tracks.back().auto_repeat = is_auto;
            }
    }
    return out;
}

// ── placement (CSS Grid 8.5) ──────────────────────────────────────────────────────────────────────────────────────
struct occupancy_s {
    std::vector<std::vector<uint8_t>> rows;   // [major][minor]
    bool overlaps(int major, int minor, int major_span, int minor_span) const {
        for (int m = major; m < major + major_span; ++m) {
            if (m >= static_cast<int>(rows.size())) break;
            const auto& row = rows[static_cast<size_t>(m)];
            for (int n = minor; n < minor + minor_span && n < static_cast<int>(row.size()); ++n)
                if (row[static_cast<size_t>(n)]) return true;
        }
        return false;
    }
    void mark(int major, int minor, int major_span, int minor_span) {
        if (major + major_span > static_cast<int>(rows.size())) rows.resize(static_cast<size_t>(major + major_span));
        for (int m = major; m < major + major_span; ++m) {
            auto& row = rows[static_cast<size_t>(m)];
            if (minor + minor_span > static_cast<int>(row.size())) row.resize(static_cast<size_t>(minor + minor_span), 0);
            for (int n = minor; n < minor + minor_span; ++n) row[static_cast<size_t>(n)] = 1;
        }
    }
};

struct placement_result_s {
    int count[2] = {0, 0};   // total tracks per axis (negative-direction implicit + explicit + implicit)
    int bias[2] = {0, 0};    // tracks before the explicit grid
};

placement_result_s place_items(std::vector<item_s>& items, int explicit_count[2], uint8_t flow) {
    const bool column_flow = (flow & grid_flow_column) != 0, dense = (flow & grid_flow_dense) != 0;
    const int major = column_flow ? 0 : 1, minor = 1 - major;   // axis index of the major / minor (auto-placement) axis
    placement_result_s out;
    // Definite positions may reach before the explicit grid: shift everything by `bias`.
    int minimum_start[2] = {0, 0};
    for (auto& item : items)
        for (int a = 0; a < 2; ++a) if (item.request[a].definite) minimum_start[a] = std::min(minimum_start[a], item.request[a].start);
    for (int a = 0; a < 2; ++a) out.bias[a] = std::min(-minimum_start[a], kMaxTracks);
    for (auto& item : items)
        for (int a = 0; a < 2; ++a) if (item.request[a].definite) {
            item.request[a].start = std::clamp(item.request[a].start + out.bias[a], 0, kMaxTracks - 1);
            item.request[a].span = std::min(item.request[a].span, kMaxTracks - item.request[a].start);
        }
    int count[2] = {explicit_count[0] + out.bias[0], explicit_count[1] + out.bias[1]};
    occupancy_s occupancy;   // indexed [major][minor]
    const auto place = [&](item_s& item, int maj, int min) {
        maj = std::clamp(maj, 0, kMaxTracks - 1);
        item.start[major] = maj; item.start[minor] = std::clamp(min, 0, kMaxTracks - 1);
        item.span[major] = std::min(item.request[major].span, kMaxTracks - maj);
        item.span[minor] = std::min(item.request[minor].span, kMaxTracks - item.start[minor]);
        item.placed = true;
        occupancy.mark(item.start[major], item.start[minor], item.span[major], item.span[minor]);
        count[major] = std::max(count[major], item.start[major] + item.span[major]);
        count[minor] = std::max(count[minor], item.start[minor] + item.span[minor]);
    };
    // Step 1: both axes definite.
    for (auto& item : items)
        if (item.request[0].definite && item.request[1].definite)
            place(item, item.request[major].start, item.request[minor].start);
    // Step 2: definite major position (locked to a row in row flow), automatic minor position.
    std::vector<int> row_cursor;   // sparse: end of the last item placed in this row by this step
    for (auto& item : items) {
        if (item.placed || !item.request[major].definite) continue;
        const int maj = item.request[major].start, span_maj = std::min(item.request[major].span, kMaxTracks - maj);
        const int span_min = item.request[minor].span;
        if (static_cast<size_t>(maj) >= row_cursor.size()) row_cursor.resize(static_cast<size_t>(maj) + 1, 0);
        int min = dense ? 0 : row_cursor[static_cast<size_t>(maj)];
        while (min < kMaxTracks - span_min && occupancy.overlaps(maj, min, span_maj, span_min)) ++min;
        place(item, maj, min);
        row_cursor[static_cast<size_t>(maj)] = item.start[minor] + item.span[minor];
    }
    // Step 3: columns (minor tracks) of the implicit grid: also wide enough for the widest remaining item.
    for (auto& item : items) if (!item.placed) count[minor] = std::max(count[minor], std::min(item.request[minor].span, kMaxTracks));
    // Step 4: the remaining items with the auto-placement cursor.
    int cursor_major = 0, cursor_minor = 0;
    for (auto& item : items) {
        if (item.placed) continue;
        const int span_maj = item.request[major].span, span_min = item.request[minor].span;
        if (item.request[minor].definite) {
            const int min = item.request[minor].start;
            if (dense) cursor_major = 0;
            else if (min < cursor_minor) ++cursor_major;
            cursor_minor = min;
            while (cursor_major < kMaxTracks - 1 && occupancy.overlaps(cursor_major, min, span_maj, span_min)) ++cursor_major;
            place(item, cursor_major, min);
        } else {
            if (dense) { cursor_major = 0; cursor_minor = 0; }
            for (;;) {
                while (cursor_minor + span_min <= count[minor] && occupancy.overlaps(cursor_major, cursor_minor, span_maj, span_min)) ++cursor_minor;
                if (cursor_minor + span_min <= count[minor] || cursor_major >= kMaxTracks - 1) break;
                ++cursor_major; cursor_minor = 0;
            }
            if (cursor_minor + span_min > count[minor]) cursor_minor = std::max(0, count[minor] - span_min);
            place(item, cursor_major, cursor_minor);
        }
    }
    out.count[0] = count[0]; out.count[1] = count[1];
    return out;
}

// ── track sizing (CSS Grid 12) ────────────────────────────────────────────────────────────────────────────────────
// Equal distribution of `extra` over `values`, each bounded by `room` (kInf = unbounded); frozen tracks keep their cap.
void distribute_equally(const std::vector<float*>& values, const std::vector<float>& room, float extra) {
    const size_t n = values.size();
    if (n == 0 || !(extra > 0.f)) return;
    std::vector<float> given(n, 0.f);
    std::vector<bool> frozen(n, false);
    float remaining = extra;
    for (size_t iteration = 0; iteration <= n && remaining > 1e-5f; ++iteration) {
        size_t active = 0;
        for (size_t i = 0; i < n; ++i) if (!frozen[i]) ++active;
        if (!active) break;
        const float share = remaining / static_cast<float>(active);
        float used = 0.f;
        bool any_frozen = false;
        for (size_t i = 0; i < n; ++i) {
            if (frozen[i]) continue;
            const float left = std::max(0.f, room[i] - given[i]);
            if (left <= share) { given[i] += left; used += left; frozen[i] = true; any_frozen = true; }
            else { given[i] += share; used += share; }
        }
        remaining -= used;
        if (!any_frozen) break;
    }
    for (size_t i = 0; i < n; ++i) *values[i] += given[i];
}

// find-the-size-of-an-fr (12.7.1): `space` is the space to fill (gaps already removed) by the flexible tracks among `idx`.
double find_fr(const std::vector<track_s>& tracks, const std::vector<size_t>& idx, double space) {
    double inflexible = 0.0;
    std::vector<bool> inflex(tracks.size(), false);
    for (const size_t i : idx) if (!(tracks[i].flex > 0.f)) inflex[i] = true;
    for (;;) {
        inflexible = 0.0;
        double sum = 0.0;
        for (const size_t i : idx) {
            if (inflex[i]) inflexible += tracks[i].base; else sum += tracks[i].flex;
        }
        if (sum <= 0.0) return 0.0;
        const double leftover = space - inflexible;
        const double hypothetical = leftover / std::max(sum, 1.0);
        bool restart = false;
        for (const size_t i : idx)
            if (!inflex[i] && double(tracks[i].base) > hypothetical * double(tracks[i].flex) + 1e-9) { inflex[i] = true; restart = true; }
        if (!restart) return std::max(0.0, hypothetical);
    }
}

struct sizing_s {
    std::vector<track_s>& tracks;
    std::vector<item_s*>& items;
    int axis;
    float gap;
    float space;                  // NaN: indefinite
    constraint_e constraint;
    bool stretch_auto;
    std::function<float(item_s&, int)> contribution;
};

bool spans_flexible(const sizing_s& s, const item_s& item) {
    for (int i = item.start[s.axis]; i < item.start[s.axis] + item.span[s.axis]; ++i) if (s.tracks[static_cast<size_t>(i)].flex > 0.f) return true;
    return false;
}
double spanned_base(const sizing_s& s, const item_s& item, bool use_limit) {
    double sum = double(item.span[s.axis] - 1) * s.gap;
    for (int i = item.start[s.axis]; i < item.start[s.axis] + item.span[s.axis]; ++i) {
        const auto& t = s.tracks[static_cast<size_t>(i)];
        sum += (use_limit && std::isfinite(t.limit)) ? t.limit : t.base;
    }
    return sum;
}

void size_tracks(sizing_s& s) {
    auto& tracks = s.tracks;
    const size_t n = tracks.size();
    // 12.4 initialise
    for (auto& t : tracks) {
        t.base = t.def.min.kind == grid_breadth_kind::px ? clamp_px(t.def.min.value) : 0.f;
        t.limit = t.def.max.kind == grid_breadth_kind::px ? clamp_px(t.def.max.value) : kInf;
        t.flex = t.def.max.kind == grid_breadth_kind::fr ? std::clamp(t.def.max.value, 0.f, 1.0e9f) : 0.f;
        if (t.collapsed) { t.base = 0.f; t.limit = 0.f; t.flex = 0.f; }
        if (t.limit < t.base) t.limit = t.base;
    }
    const auto is_min_kind = [&](const track_s& t, grid_breadth_kind k) { return t.def.min.kind == k; };
    const auto intrinsic_max = [&](const track_s& t) {
        return t.def.max.kind == grid_breadth_kind::auto_ || t.def.max.kind == grid_breadth_kind::min_content ||
               t.def.max.kind == grid_breadth_kind::max_content;
    };

    // 12.5 resolve intrinsic track sizes: items by increasing span; spans over flexible tracks come last.
    std::vector<item_s*> ordered;
    for (auto* item : s.items) if (item->span[s.axis] >= 1) ordered.push_back(item);
    std::stable_sort(ordered.begin(), ordered.end(), [&](item_s* a, item_s* b) { return a->span[s.axis] < b->span[s.axis]; });
    const auto affected_tracks = [&](const item_s& item, const std::function<bool(const track_s&)>& pred) {
        std::vector<size_t> idx;
        for (int i = item.start[s.axis]; i < item.start[s.axis] + item.span[s.axis]; ++i)
            if (!tracks[static_cast<size_t>(i)].collapsed && pred(tracks[static_cast<size_t>(i)])) idx.push_back(static_cast<size_t>(i));
        return idx;
    };
    size_t cursor = 0;
    while (cursor < ordered.size()) {
        const int span = ordered[cursor]->span[s.axis];
        size_t end = cursor;
        while (end < ordered.size() && ordered[end]->span[s.axis] == span) ++end;
        std::vector<item_s*> group;
        for (size_t i = cursor; i < end; ++i) if (!spans_flexible(s, *ordered[i])) group.push_back(ordered[i]);
        cursor = end;
        if (group.empty()) continue;
        struct base_phase_s { grid_breadth_kind kind; int contribution; bool cap; };
        // Base sizes: auto minimum (minimum contribution), min-content, max-content minimums.
        const base_phase_s phases[] = {
            {grid_breadth_kind::auto_, kMinimum, true}, {grid_breadth_kind::min_content, kMinContent, true},
            {grid_breadth_kind::max_content, kMaxContent, false}};
        for (const auto& phase : phases) {
            std::vector<float> planned(n, 0.f);
            for (auto* item : group) {
                const auto idx = affected_tracks(*item, [&](const track_s& t) { return is_min_kind(t, phase.kind); });
                if (idx.empty()) continue;
                const double extra = double(s.contribution(*item, phase.contribution)) - spanned_base(s, *item, false);
                if (!(extra > 0.0)) continue;
                std::vector<float> bases(idx.size());
                std::vector<float*> values(idx.size());
                std::vector<float> room(idx.size());
                for (size_t k = 0; k < idx.size(); ++k) {
                    bases[k] = 0.f; values[k] = &bases[k];
                    room[k] = phase.cap && std::isfinite(tracks[idx[k]].limit) ? std::max(0.f, tracks[idx[k]].limit - tracks[idx[k]].base) : kInf;
                }
                distribute_equally(values, room, static_cast<float>(std::min(extra, double(kMaxTrackPx) * 4)));
                for (size_t k = 0; k < idx.size(); ++k) planned[idx[k]] = std::max(planned[idx[k]], bases[k]);
            }
            for (size_t i = 0; i < n; ++i) tracks[i].base = clamp_px(tracks[i].base + planned[i]);
        }
        // Growth limits: min-content maximums, then auto / max-content maximums.
        struct limit_phase_s { bool min_content_kind; int contribution; };
        const limit_phase_s limit_phases[] = {{true, kMinContent}, {false, kMaxContent}};
        for (const auto& phase : limit_phases) {
            std::vector<float> planned(n, 0.f);
            std::vector<bool> touched(n, false);
            for (auto* item : group) {
                const auto idx = affected_tracks(*item, [&](const track_s& t) {
                    return phase.min_content_kind ? t.def.max.kind == grid_breadth_kind::min_content
                                                  : t.def.max.kind == grid_breadth_kind::auto_ || t.def.max.kind == grid_breadth_kind::max_content;
                });
                if (idx.empty()) continue;
                const double extra = double(s.contribution(*item, phase.contribution)) - spanned_base(s, *item, true);
                for (const size_t i : idx) touched[i] = true;
                if (!(extra > 0.0)) continue;
                std::vector<float> amounts(idx.size(), 0.f);
                std::vector<float*> values(idx.size());
                for (size_t k = 0; k < idx.size(); ++k) values[k] = &amounts[k];
                distribute_equally(values, std::vector<float>(idx.size(), kInf), static_cast<float>(std::min(extra, double(kMaxTrackPx) * 4)));
                for (size_t k = 0; k < idx.size(); ++k) planned[idx[k]] = std::max(planned[idx[k]], amounts[k]);
            }
            for (size_t i = 0; i < n; ++i) {
                if (!touched[i] || !intrinsic_max(tracks[i])) continue;
                tracks[i].limit = clamp_px((std::isfinite(tracks[i].limit) ? tracks[i].limit : tracks[i].base) + planned[i]);
            }
        }
        for (size_t i = 0; i < n; ++i) if (tracks[i].limit < tracks[i].base) tracks[i].limit = tracks[i].base;
    }
    // Step 4: items crossing a flexible track raise the base size of the flexible tracks they span.
    {
        std::vector<float> planned(n, 0.f);
        std::vector<item_s*> flex_items;
        for (auto* item : ordered) if (spans_flexible(s, *item)) flex_items.push_back(item);
        for (auto* item : flex_items) {
            const auto idx = affected_tracks(*item, [&](const track_s& t) {
                return t.flex > 0.f && (t.def.min.kind == grid_breadth_kind::auto_ || t.def.min.kind == grid_breadth_kind::min_content ||
                                        t.def.min.kind == grid_breadth_kind::max_content);
            });
            if (idx.empty()) continue;
            const double extra = double(s.contribution(*item, kMinimum)) - spanned_base(s, *item, false);
            if (!(extra > 0.0)) continue;
            std::vector<float> amounts(idx.size(), 0.f);
            std::vector<float*> values(idx.size());
            for (size_t k = 0; k < idx.size(); ++k) values[k] = &amounts[k];
            distribute_equally(values, std::vector<float>(idx.size(), kInf), static_cast<float>(std::min(extra, double(kMaxTrackPx) * 4)));
            for (size_t k = 0; k < idx.size(); ++k) planned[idx[k]] = std::max(planned[idx[k]], amounts[k]);
        }
        for (size_t i = 0; i < n; ++i) tracks[i].base = clamp_px(tracks[i].base + planned[i]);
    }
    // Remaining infinite growth limits (no item, or flexible tracks) become the base size.
    for (auto& t : tracks) if (!std::isfinite(t.limit) || t.limit < t.base) t.limit = t.base;

    double gaps_total = 0.0;
    size_t visible = 0;
    for (const auto& t : tracks) if (!t.collapsed) ++visible;
    if (visible > 1) gaps_total = double(visible - 1) * s.gap;

    // 12.6 maximise tracks
    if (s.constraint == constraint_e::definite && std::isfinite(s.space)) {
        double sum = gaps_total;
        for (const auto& t : tracks) sum += t.base;
        const double free = double(s.space) - sum;
        if (free > 0.0) {
            std::vector<float*> values;
            std::vector<float> room;
            for (auto& t : tracks) { if (t.collapsed) continue; values.push_back(&t.base); room.push_back(std::max(0.f, t.limit - t.base)); }
            distribute_equally(values, room, static_cast<float>(free));
        }
    } else if (s.constraint != constraint_e::min_content) {
        for (auto& t : tracks) t.base = t.limit;
    }

    // 12.7 expand flexible tracks
    std::vector<size_t> all;
    for (size_t i = 0; i < n; ++i) if (!tracks[i].collapsed) all.push_back(i);
    bool has_flex = false;
    for (const size_t i : all) if (tracks[i].flex > 0.f) has_flex = true;
    if (has_flex) {
        double fraction = 0.0;
        if (s.constraint == constraint_e::definite && std::isfinite(s.space)) {
            fraction = find_fr(tracks, all, double(s.space) - gaps_total);
        } else if (s.constraint == constraint_e::max_content || (s.constraint == constraint_e::definite)) {
            for (const size_t i : all) if (tracks[i].flex > 0.f) fraction = std::max(fraction, double(tracks[i].base) / std::max(1.0, double(tracks[i].flex)));
            for (auto* item : s.items) {
                if (!spans_flexible(s, *item)) continue;
                std::vector<size_t> idx;
                for (int i = item->start[s.axis]; i < item->start[s.axis] + item->span[s.axis]; ++i)
                    if (!tracks[static_cast<size_t>(i)].collapsed) idx.push_back(static_cast<size_t>(i));
                const double space = double(s.contribution(*item, kMaxContent)) - double(std::max<size_t>(1, idx.size()) - 1) * s.gap;
                fraction = std::max(fraction, find_fr(tracks, idx, space));
            }
        }
        for (const size_t i : all)
            if (tracks[i].flex > 0.f) tracks[i].base = clamp_px(std::max(tracks[i].base, static_cast<float>(fraction * double(tracks[i].flex))));
    }

    // 12.8 stretch auto tracks (content distribution normal/stretch, definite free space)
    if (s.stretch_auto && s.constraint == constraint_e::definite && std::isfinite(s.space)) {
        double sum = gaps_total;
        for (const size_t i : all) sum += tracks[i].base;
        const double free = double(s.space) - sum;
        std::vector<size_t> autos;
        for (const size_t i : all) if (tracks[i].def.max.kind == grid_breadth_kind::auto_) autos.push_back(i);
        if (free > 0.0 && !autos.empty())
            for (const size_t i : autos) tracks[i].base = clamp_px(tracks[i].base + static_cast<float>(free / double(autos.size())));
    }
}

// Content distribution (CSS Box Alignment 5): offset of the first track and the extra space added between tracks.
struct distribution_s { float offset = 0.f, between = 0.f; };
distribution_s distribute_content(grid_align mode, float free, size_t tracks) {
    distribution_s d;
    if (!std::isfinite(free) || tracks == 0) return d;
    switch (mode) {
    case grid_align::end: d.offset = free; break;
    case grid_align::center: d.offset = free / 2.f; break;
    case grid_align::space_between:
        if (free > 0.f && tracks > 1) d.between = free / static_cast<float>(tracks - 1);
        break;
    case grid_align::space_around:
        if (free > 0.f) { d.between = free / static_cast<float>(tracks); d.offset = d.between / 2.f; }
        break;
    case grid_align::space_evenly:
        if (free > 0.f) { d.between = free / static_cast<float>(tracks + 1); d.offset = d.between; }
        break;
    default: break;
    }
    return d;
}

struct grid_layout_s {
    const aether_layout_engine_s* engine;
    const StyleLookup* styles;
    aether_layout_box_s* parent_box;
    aether_node_s* parent;
    aether_rectf content;
    const BoxStyleSnapshot& style;
    aether_layout_result_s* result;
    grid_style_ref grid;   // container sidecar (null == defaults)

    const grid_style_s& container() const { static const grid_style_s defaults; return grid ? *grid : defaults; }

    aether_thicknessf margins(const item_s& item, float reference) const {
        return resolve_margin_edges(engine, item.style.margin, reference, item.style);
    }
    bool width_is_auto(const item_s& item) const {
        const auto measures = layout_measures(styles, item.node);
        return item.style.width.unit == AETHER_CSS_UNIT_AUTO &&
            !(measures && measures->intrinsic_keyword("width") != aether::css::intrinsic_size_keyword::none);
    }
    grid_align inline_alignment(const item_s& item) const {
        const auto self = item.grid ? item.grid->justify_self : grid_align::auto_;
        return self == grid_align::auto_ ? container().justify_items : self;
    }
    int32_t block_alignment(const item_s& item) const {
        return item.style.align_self == AETHER_ALIGN_SELF_AUTO ? style.align_items : item.style.align_self;
    }
    // Forced border-box width of an item in an area of `area_width` (NaN: natural size).
    float item_width(const item_s& item, float area_width) const {
        if (!width_is_auto(item)) return NAN;
        const auto margin = margins(item, area_width);
        const bool auto_margin = is_auto_margin(item.style.margin.left) || is_auto_margin(item.style.margin.right);
        const auto align = inline_alignment(item);
        if ((align == grid_align::normal || align == grid_align::stretch) && !auto_margin)
            return std::max(0.f, area_width - aether_thicknessf_horizontal(margin));
        return atomic_inline_fit_width(engine, styles, item.node, area_width, result);
    }

    // Row contribution: outer height of the item when laid out at its column area width (height percentages resolve as
    // auto, like any content-based measurement). Memoised so nested auto-row grids are measured once per width.
    float measure_height(const item_s& item, float area_width) const {
        const float forced = item_width(item, area_width);
        const auto key = std::make_tuple(static_cast<const aether_node_s*>(item.node), std::bit_cast<uint32_t>(area_width), std::bit_cast<uint32_t>(forced));
        const auto found = result->grid_measure_memo.find(key);
        if (found != result->grid_measure_memo.end()) return found->second;
        float outer = 0.f;
        {
            detached_layout_scope_s detached(result);
            auto* box = layout_element(engine, styles, item.node, {0.f, 0.f, area_width, NAN}, std::nullopt, 0.f, false,
                std::isfinite(forced) ? forced : 0.f, std::isfinite(forced), 0.f, forced_height_kind_e::none, true, result);
            outer = box->margin_box.height;
            delete box;
        }
        if (!std::isfinite(outer)) outer = 0.f;
        result->grid_measure_memo.emplace(key, outer);
        return outer;
    }

    // Column contributions (margin box widths) from the intrinsic sizing machinery.
    void measure_columns(item_s& item, float maximum) const {
        if (std::isfinite(item.contribution[0][kMinContent])) return;
        const auto widths = measure_child_natural_widths(engine, styles, item.node, maximum, result, {true, true},
            child_width_context_e::intrinsic_contribution);
        item.contribution[0][kMinContent] = std::max(0.f, widths.min_content);
        item.contribution[0][kMaxContent] = std::max(item.contribution[0][kMinContent], widths.max_content);
        // Automatic minimum size (CSS Grid 6.6): zero for scroll containers, the explicit min-width when given, else the
        // content-based minimum (min-content, already limited by a definite width).
        const auto margin = resolve_margin_edges(engine, item.style.margin, 0.f, item.style);
        const auto padding = resolve_padding_edges(engine, item.style.padding, 0.f, item.style, padding_resolution_phase_e::intrinsic_cyclic);
        const auto border = resolve_border_edges(engine, item.style, maximum);
        const float decorations = aether_thicknessf_horizontal(padding) + aether_thicknessf_horizontal(border);
        const auto measures = layout_measures(styles, item.node);
        const bool min_keyword = measures && measures->intrinsic_keyword("min-width") != aether::css::intrinsic_size_keyword::none;
        float minimum = item.contribution[0][kMinContent];
        const float explicit_min = min_keyword ? NAN : resolve(engine, item.style.min_width, maximum, item.style);
        if (std::isfinite(explicit_min)) {
            minimum = std::max(0.f, explicit_min) + (item.style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX ? decorations : 0.f) +
                aether_thicknessf_horizontal(margin);
        } else if (flex_automatic_minimum_is_zero_for_overflow(item.style.overflow_x)) {
            minimum = decorations + aether_thicknessf_horizontal(margin);
        }
        item.contribution[0][kMinimum] = std::min(minimum, item.contribution[0][kMaxContent]);
    }
    void measure_rows(item_s& item, float area_width) const {
        const float height = measure_height(item, area_width);
        item.contribution[1][kMinContent] = item.contribution[1][kMaxContent] = height;
        const auto margin = resolve_margin_edges(engine, item.style.margin, area_width, item.style);
        const auto padding = resolve_padding_edges(engine, item.style.padding, area_width, item.style);
        const auto border = resolve_border_edges(engine, item.style, area_width);
        const float decorations = aether_thicknessf_vertical(padding) + aether_thicknessf_vertical(border);
        float minimum = height;
        const float explicit_min = item.style.min_height.unit == AETHER_CSS_UNIT_AUTO ||
            length_depends_on_percentage(item.style.min_height) ? NAN : resolve(engine, item.style.min_height, 0.f, item.style);
        if (std::isfinite(explicit_min)) {
            minimum = std::max(0.f, explicit_min) + (item.style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX ? decorations : 0.f) +
                aether_thicknessf_vertical(margin);
        } else if (flex_automatic_minimum_is_zero_for_overflow(item.style.overflow_y)) {
            minimum = decorations + aether_thicknessf_vertical(margin);
        }
        item.contribution[1][kMinimum] = std::min(minimum, height);
    }
};

float track_area_size(const std::vector<track_s>& tracks, int start, int span, float gap) {
    float size = 0.f;
    int visible = 0;
    for (int i = start; i < start + span && i < static_cast<int>(tracks.size()); ++i) {
        if (tracks[static_cast<size_t>(i)].collapsed) continue;
        size += tracks[static_cast<size_t>(i)].base; ++visible;
    }
    return size + (visible > 1 ? gap * static_cast<float>(visible - 1) : 0.f);
}

struct grid_model_s {
    std::vector<item_s> items;
    std::vector<item_s*> pointers;
    expanded_template_s columns, rows;
    int explicit_count[2] = {0, 0};
    placement_result_s placement;
    std::vector<track_s> column_tracks, row_tracks;
    float column_gap = 0.f, row_gap = 0.f;
};

// Items, placement and (unsized) track lists. width/height are the container's content size, NaN when indefinite.
void prepare_model(const grid_layout_s& layout, const std::vector<aether_node_s*>& children, float width, float height,
                   bool intrinsic_gaps, grid_model_s& m) {
    const auto& container = layout.container();
    m.column_gap = clamp_px(layout_used_gap(layout.styles, layout.parent, layout.style, false, intrinsic_gaps ? 0.f : width, !intrinsic_gaps));
    m.row_gap = clamp_px(layout_used_gap(layout.styles, layout.parent, layout.style, true,
        std::isfinite(height) ? height : 0.f, std::isfinite(height) && !intrinsic_gaps));
    m.columns = expand_template(container.columns, width, m.column_gap);
    m.rows = expand_template(container.rows, height, m.row_gap);
    m.explicit_count[0] = static_cast<int>(m.columns.tracks.size());
    m.explicit_count[1] = static_cast<int>(m.rows.tracks.size());
    m.items.assign(children.size(), item_s{});
    for (size_t i = 0; i < children.size(); ++i) {
        auto& item = m.items[i];
        item.node = children[i];
        item.style = get_style(layout.styles, children[i]);
        const auto item_measures = layout_measures(layout.styles, children[i]);
        item.grid = item_measures ? item_measures->grid() : grid_style_ref{};
        const grid_style_s defaults;
        const auto& g = item.grid ? *item.grid : defaults;
        item.request[0] = resolve_axis_request(g.col_start, g.col_end, m.explicit_count[0]);
        item.request[1] = resolve_axis_request(g.row_start, g.row_end, m.explicit_count[1]);
    }
    m.placement = place_items(m.items, m.explicit_count, container.auto_flow);
    // Track lists: negative-direction implicit tracks, explicit tracks, positive-direction implicit tracks.
    const auto build = [&](expanded_template_s& expanded, const std::vector<grid_track_size>& auto_defs, int axis, float space) {
        std::vector<track_s> tracks;
        const int bias = m.placement.bias[axis], total = m.placement.count[axis], explicit_n = m.explicit_count[axis];
        const size_t pattern = auto_defs.empty() ? 1 : auto_defs.size();
        const auto auto_def = [&](size_t k) { return auto_defs.empty() ? grid_track_size{} : auto_defs[k]; };
        for (int i = 0; i < total; ++i) {
            if (i < bias) tracks.push_back(make_track(auto_def(pattern - 1 - static_cast<size_t>(bias - 1 - i) % pattern), space));
            else if (i < bias + explicit_n) tracks.push_back(expanded.tracks[static_cast<size_t>(i - bias)]);
            else tracks.push_back(make_track(auto_def(static_cast<size_t>(i - bias - explicit_n) % pattern), space));
        }
        return tracks;
    };
    m.column_tracks = build(m.columns, container.auto_columns, 0, width);
    m.row_tracks = build(m.rows, container.auto_rows, 1, height);
    m.pointers.clear();
    for (auto& item : m.items) m.pointers.push_back(&item);
    // auto-fit: repetitions that hold no item collapse to zero size together with their gutter (CSS Grid 7.2.3.2).
    const auto collapse = [&](std::vector<track_s>& tracks, const expanded_template_s& expanded, int axis) {
        if (!expanded.auto_fit) return;
        const int first = m.placement.bias[axis] + static_cast<int>(expanded.repeat_first);
        for (int k = first; k < first + static_cast<int>(expanded.repeat_count) && k < static_cast<int>(tracks.size()); ++k) {
            bool used = false;
            for (const auto& item : m.items) if (item.start[axis] <= k && k < item.start[axis] + item.span[axis]) { used = true; break; }
            if (!used) tracks[static_cast<size_t>(k)].collapsed = true;
        }
    };
    collapse(m.column_tracks, m.columns, 0);
    collapse(m.row_tracks, m.rows, 1);
}

std::function<float(item_s&, int)> column_contribution(const grid_layout_s& layout, float maximum) {
    return [&layout, maximum](item_s& item, int kind) { layout.measure_columns(item, maximum); return item.contribution[0][kind]; };
}

float total_extent(const std::vector<track_s>& tracks, float gap) { return track_area_size(tracks, 0, static_cast<int>(tracks.size()), gap); }

} // namespace

float layout_grid_children(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_layout_box_s* parent_box,
    aether_node_s* parent,
    aether_rectf content,
    const BoxStyleSnapshot& style,
    aether_layout_result_s* result,
    float min_content_height,
    float max_content_height)
{
    const auto measures = layout_measures(styles, parent);
    grid_layout_s layout{engine, styles, parent_box, parent, content, style, result, measures ? measures->grid() : grid_style_ref{}};
    const auto& container = layout.container();
    const auto& children = collect_flex_items(styles, result, parent, style);

    const float width = std::max(0.f, content.width);
    const bool height_definite = std::isfinite(content.height);
    const float height = height_definite ? std::max(0.f, content.height) : NAN;
    grid_model_s m;
    prepare_model(layout, children, width, height, false, m);

    // Columns first (the inline size is definite), then rows with the item heights at their final column widths.
    sizing_s column_sizing{m.column_tracks, m.pointers, 0, m.column_gap, width, constraint_e::definite,
        container.justify_content == grid_align::normal || container.justify_content == grid_align::stretch,
        column_contribution(layout, width)};
    size_tracks(column_sizing);
    const auto row_contribution = [&](item_s& item, int kind) {
        if (!std::isfinite(item.contribution[1][kind]))
            layout.measure_rows(item, track_area_size(m.column_tracks, item.start[0], item.span[0], m.column_gap));
        return item.contribution[1][kind];
    };
    const bool stretch_rows = container.align_content == grid_align::normal || container.align_content == grid_align::stretch;
    const auto pristine_rows = m.row_tracks;
    const auto size_rows = [&](float space, constraint_e constraint) {
        m.row_tracks = pristine_rows;
        sizing_s row_sizing{m.row_tracks, m.pointers, 1, m.row_gap, space, constraint, stretch_rows, row_contribution};
        size_tracks(row_sizing);
    };
    float effective_height = height;
    if (height_definite) {
        size_rows(height, constraint_e::definite);
    } else {
        size_rows(NAN, constraint_e::max_content);
        // min-height / max-height make the free space definite for fr rows and stretching (CSS Grid 12.7.1).
        const float natural = total_extent(m.row_tracks, m.row_gap);
        float clamped = natural;
        if (std::isfinite(max_content_height)) clamped = std::min(clamped, max_content_height);
        if (std::isfinite(min_content_height)) clamped = std::max(clamped, min_content_height);
        if (std::abs(clamped - natural) > 1e-4f) {
            size_rows(clamped, constraint_e::definite);
            effective_height = clamped;
        }
    }

    // Positions (content distribution), then item layout in placement order = order-modified document order.
    const float columns_extent = total_extent(m.column_tracks, m.column_gap), rows_extent = total_extent(m.row_tracks, m.row_gap);
    const auto positions = [&](const std::vector<track_s>& tracks, float gap, float space, float extent, grid_align mode) {
        std::vector<float> at(tracks.size() + 1, 0.f);
        size_t visible = 0;
        for (const auto& t : tracks) if (!t.collapsed) ++visible;
        const auto d = distribute_content(mode, std::isfinite(space) ? space - extent : NAN, visible);
        float cursor = d.offset;
        for (size_t i = 0; i < tracks.size(); ++i) {
            at[i] = cursor;
            if (!tracks[i].collapsed) cursor += tracks[i].base + gap + d.between;
        }
        at[tracks.size()] = cursor;
        return at;
    };
    const auto column_at = positions(m.column_tracks, m.column_gap, width, columns_extent, container.justify_content);
    const auto row_at = positions(m.row_tracks, m.row_gap, effective_height, rows_extent, container.align_content);

    for (auto& item : m.items) {
        const float area_w = track_area_size(m.column_tracks, item.start[0], item.span[0], m.column_gap);
        const float area_h = track_area_size(m.row_tracks, item.start[1], item.span[1], m.row_gap);
        const aether_rectf area{content.x + column_at[static_cast<size_t>(item.start[0])],
                                content.y + row_at[static_cast<size_t>(item.start[1])], area_w, area_h};
        const auto margin = resolve_margin_edges(engine, item.style.margin, area_w, item.style);
        const float forced_w = layout.item_width(item, area_w);
        const bool vertical_auto = is_auto_margin(item.style.margin.top) || is_auto_margin(item.style.margin.bottom);
        const bool stretch_h = layout.block_alignment(item) == AETHER_ALIGN_STRETCH && item.style.height.unit == AETHER_CSS_UNIT_AUTO &&
            !vertical_auto;
        const float forced_h = std::max(0.f, area_h - aether_thicknessf_vertical(margin));
        auto* box = layout_element(engine, styles, item.node, area, std::optional<float>(area_h), area.y, false,
            std::isfinite(forced_w) ? forced_w : 0.f, std::isfinite(forced_w), stretch_h ? forced_h : 0.f,
            stretch_h ? forced_height_kind_e::definite : forced_height_kind_e::none, true, result);
        // Auto margins take the free space of their axis before any alignment (CSS Box Alignment 4.2).
        const bool h_before = is_auto_margin(item.style.margin.left), h_after = is_auto_margin(item.style.margin.right);
        const bool v_before = is_auto_margin(item.style.margin.top), v_after = is_auto_margin(item.style.margin.bottom);
        if (h_before || h_after) {
            const auto r = aether_resolve_auto_margin_pair(area_w, box->margin_box.width, 0.f, 0.f, h_before, h_after);
            layout_add_auto_margin_space(box, r.before, 0.f, r.after, 0.f);
        } else {
            const auto align = layout.inline_alignment(item);
            const float free = area_w - box->margin_box.width;
            const float offset = align == grid_align::end ? free : align == grid_align::center ? free / 2.f : 0.f;
            if (offset != 0.f) offset_box(box, offset, 0.f);
        }
        if (v_before || v_after) {
            const auto r = aether_resolve_auto_margin_pair(area_h, box->margin_box.height, 0.f, 0.f, v_before, v_after);
            layout_add_auto_margin_space(box, 0.f, r.before, 0.f, r.after);
        } else {
            const int32_t align = layout.block_alignment(item);
            const float free = area_h - box->margin_box.height;
            const float offset = align == AETHER_ALIGN_END ? free : align == AETHER_ALIGN_CENTER ? free / 2.f : 0.f;
            if (offset != 0.f) offset_box(box, 0.f, offset);
        }
        parent_box->add_child(box);
    }
    return rows_extent;
}

// Intrinsic sizes of a grid container (CSS Grid 12.1): the columns sized under a min-content / max-content constraint
// with the container's inline size indefinite, plus the container's own padding and border.
intrinsic_widths_s measure_intrinsic_grid_widths(
    const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_node_s* element, const BoxStyleSnapshot& style,
    aether_thicknessf padding, aether_thicknessf border, float maximum,
    aether_layout_result_s* result, intrinsic_width_request_s request)
{
    const auto measures = layout_measures(styles, element);
    grid_layout_s layout{engine, styles, nullptr, element, {0.f, 0.f, maximum, NAN}, style, result, measures ? measures->grid() : grid_style_ref{}};
    const auto& children = collect_flex_items(styles, result, element, style);
    grid_model_s m;
    prepare_model(layout, children, NAN, NAN, true, m);
    const float decoration = aether_thicknessf_horizontal(padding) + aether_thicknessf_horizontal(border);
    const auto pristine = m.column_tracks;
    intrinsic_widths_s out;
    const auto run = [&](constraint_e constraint) {
        m.column_tracks = pristine;
        sizing_s sizing{m.column_tracks, m.pointers, 0, m.column_gap, NAN, constraint, false, column_contribution(layout, maximum)};
        size_tracks(sizing);
        return total_extent(m.column_tracks, m.column_gap) + decoration;
    };
    if (request.minimum) out.min_content = run(constraint_e::min_content);
    if (request.maximum) out.max_content = std::max(out.min_content, run(constraint_e::max_content));
    return out;
}

float measure_intrinsic_grid_height(
    const aether_layout_engine_s* engine, const StyleLookup* styles,
    aether_node_s* element, const BoxStyleSnapshot& style,
    aether_thicknessf padding, aether_thicknessf border, float available_width,
    aether_layout_result_s* result)
{
    const float width = std::max(0.f, available_width - aether_thicknessf_horizontal(padding) - aether_thicknessf_horizontal(border));
    const auto measures = layout_measures(styles, element);
    grid_layout_s layout{engine, styles, nullptr, element, {0.f, 0.f, width, NAN}, style, result, measures ? measures->grid() : grid_style_ref{}};
    const auto& container = layout.container();
    const auto& children = collect_flex_items(styles, result, element, style);
    grid_model_s m;
    prepare_model(layout, children, width, NAN, false, m);
    sizing_s column_sizing{m.column_tracks, m.pointers, 0, m.column_gap, width, constraint_e::definite,
        container.justify_content == grid_align::normal || container.justify_content == grid_align::stretch,
        column_contribution(layout, width)};
    size_tracks(column_sizing);
    sizing_s row_sizing{m.row_tracks, m.pointers, 1, m.row_gap, NAN, constraint_e::max_content, true,
        [&](item_s& item, int kind) {
            if (!std::isfinite(item.contribution[1][kind]))
                layout.measure_rows(item, track_area_size(m.column_tracks, item.start[0], item.span[0], m.column_gap));
            return item.contribution[1][kind];
        }};
    size_tracks(row_sizing);
    return total_extent(m.row_tracks, m.row_gap) + aether_thicknessf_vertical(padding) + aether_thicknessf_vertical(border);
}
