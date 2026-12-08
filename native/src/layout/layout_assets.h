#pragma once
#include "../css/style_map_version.h"
#include "../css/frozen_measure_read.h"
#include "../dom/dom_types.h"
#include <memory>
#include <unordered_map>
#include <vector>

namespace aether::layout {
using namespace aether::style;

// Only value scalars are mutable. Every dynamic style value remains deeply const.
class BoxStyleSnapshot : public StyleScalars {
    FrozenStyleRef style_;
    FrozenMeasuresRef measures_;
public:
    // P0-05: true for an in-flow `display:inline-flex` box. `display` itself is normalised to FLEX (every
    // flex-container rule applies unchanged); only the places that decide block-level vs inline-level read this.
    bool inline_flex = false;
    // P0-04: true for a `display:grid` container. `display` is normalised to BLOCK (a block-level grid container takes
    // part in every block formatting rule of its parent); only the dispatch, the margin-collapsing exclusion, the
    // intrinsic sizing and the absolutely positioned static position read this flag.
    bool grid = false;
    // TABLES T1a: the TRUE row-group keyword (0 none, 1 table-row-group, 2 table-header-group, 3 table-footer-group). `display`
    // itself is normalised to BLOCK below (a group outside a table lays out as a block); only table layout reads this.
    uint8_t table_group = 0;
    BoxStyleSnapshot() = default;
    explicit BoxStyleSnapshot(FrozenStyleRef style, FrozenMeasuresRef measures = {})
        : StyleScalars(style->view().scalars()), style_(std::move(style)), measures_(std::move(measures)) {
        // Layout-only normalisation (P0-10): the frozen style and the ABI keep the true
        // keyword; layout treats list-item, table-caption and the table row groups as block
        // (row groups are transparent in table layout, markers/captions are not laid out yet).
        table_group = display == AETHER_DISPLAY_TABLE_ROW_GROUP ? 1 : display == AETHER_DISPLAY_TABLE_HEADER_GROUP ? 2
            : display == AETHER_DISPLAY_TABLE_FOOTER_GROUP ? 3 : 0;
        switch (display) {
        case AETHER_DISPLAY_LIST_ITEM:
        case AETHER_DISPLAY_TABLE_ROW_GROUP:
        case AETHER_DISPLAY_TABLE_HEADER_GROUP:
        case AETHER_DISPLAY_TABLE_FOOTER_GROUP:
        case AETHER_DISPLAY_TABLE_CAPTION:
            display = AETHER_DISPLAY_BLOCK;
            break;
        case AETHER_DISPLAY_INLINE_FLEX:
            // Blockification (CSS Display 3 2.7): an absolutely positioned inline-flex computes to flex.
            // A flex item never reaches the inline collectors, so it needs no special case.
            display = AETHER_DISPLAY_FLEX;
            inline_flex = position != AETHER_POSITION_ABSOLUTE && position != AETHER_POSITION_FIXED;
            break;
        case AETHER_DISPLAY_GRID:
            display = AETHER_DISPLAY_BLOCK;
            grid = true;
            break;
        default: break;
        }
    }
    // P0-06: word-break (bits 0-1: 0 normal, 1 break-all, 2 keep-all, 3 break-word) and overflow-wrap
    // (bits 2-3: 0 normal, 1 break-word, 2 anywhere). 0 when no sidecar exists == both initial.
    uint8_t text_break_bits() const noexcept {
        if (!measures_) return 0;
        const auto& scalars = measures_->scalars();
        return static_cast<uint8_t>((scalars.word_break & 3) | ((scalars.overflow_wrap & 3) << 2));
    }
    // P0-07: text-overflow (0 clip, 1 ellipsis); 0 when no sidecar exists. Not inherited.
    uint8_t text_overflow() const noexcept {
        return measures_ ? static_cast<uint8_t>(measures_->scalars().text_overflow & 1) : uint8_t(0);
    }
    bool direction_rtl() const noexcept { return measures_ && measures_->scalars().direction_rtl; }
    // UA-CB: 0 when no sidecar exists == both bits clear.
    bool blockified_from_inline() const noexcept { return measures_ && (measures_->scalars().box_flags & BOX_FLAG_BLOCKIFIED_FROM_INLINE) != 0; }
    bool appearance_none() const noexcept { return measures_ && (measures_->scalars().box_flags & BOX_FLAG_APPEARANCE_NONE) != 0; }
    // TABLES S0: border-collapse / border-spacing (inherited); initial values when no sidecar exists.
    table_style_s table_style() const noexcept { return measures_ ? measures_->scalars().table_style : table_style_s{}; }
    // V1a: vertical-align (not inherited); baseline when no sidecar exists.
    valign_style_s valign_style() const noexcept { return measures_ ? measures_->scalars().valign_style : valign_style_s{}; }
    // SCROLL-GUTTER: default (all initial) when no sidecar exists.
    scrollbar_style_s scrollbar() const noexcept { return measures_ ? measures_->scalars().scrollbar : scrollbar_style_s{}; }
    const FrozenMeasuresRef& measures_owner() const noexcept { return measures_; }
    ComputedStyleReadView view() const noexcept { return style_->view().with_scalars(*this); }
    const StyleScalars& scalars() const noexcept { return *this; }
    StyleScalars& mutable_scalars() noexcept { return *this; }
    const FrozenStyleRef& style_owner() const noexcept { return style_; }
};

class SyntheticEntry {
    const std::shared_ptr<aether_node_s> node_;
    const FrozenStyleRef style_;
    const FrozenMeasuresRef measures_;
public:
    SyntheticEntry(std::shared_ptr<aether_node_s> node, FrozenStyleRef style, FrozenMeasuresRef measures)
        : node_(std::move(node)), style_(std::move(style)), measures_(std::move(measures)) {}
    const aether_node_s* node() const noexcept { return node_.get(); }
    const FrozenStyleRef& style() const noexcept { return style_; }
    const FrozenMeasuresRef& measures() const noexcept { return measures_; }
};
using SyntheticRef = std::shared_ptr<const SyntheticEntry>;
using SyntheticIndex = std::unordered_map<const aether_node_s*, SyntheticRef>;
class MutableLayoutOverlay;
class FrozenSyntheticStore {
    const SyntheticIndex entries_;
    const ImmutableArray<SyntheticRef> ordered_;
    FrozenSyntheticStore(SyntheticIndex entries, ImmutableArray<SyntheticRef> ordered)
        : entries_(std::move(entries)), ordered_(std::move(ordered)) {}
    friend class MutableLayoutOverlay;
public:
    const SyntheticEntry* find(const aether_node_s* node) const noexcept {
        const auto it = entries_.find(node); return it == entries_.end() ? nullptr : it->second.get();
    }
    ReadOnlyArrayView<SyntheticRef> ordered_entries() const noexcept { return ordered_.view(); }
};
using FrozenSyntheticStoreRef = std::shared_ptr<const FrozenSyntheticStore>;
class MutableLayoutOverlay {
    SyntheticIndex entries_;
    std::vector<SyntheticRef> ordered_;
public:
    const SyntheticEntry* find(const aether_node_s* node) const noexcept {
        const auto it = entries_.find(node); return it == entries_.end() ? nullptr : it->second.get();
    }
    void insert(std::shared_ptr<aether_node_s> node, FrozenStyleRef style, FrozenMeasuresRef measures) {
        const auto* key = node.get();
        auto entry = std::make_shared<const SyntheticEntry>(std::move(node), std::move(style), std::move(measures));
        // Reserve before changing the index: after insertion the ordered owner push is noexcept.
        if (ordered_.size() == ordered_.capacity()) {
            const auto maximum = ordered_.max_size();
            const auto capacity = ordered_.capacity();
            if (capacity == maximum) throw std::length_error("synthetic order capacity");
            const auto next = capacity == 0 ? size_t{1} :
                capacity > maximum - capacity ? maximum : capacity * 2;
            ordered_.reserve(next);
        }
        if (!entries_.emplace(key, entry).second) throw std::invalid_argument("duplicate synthetic node");
        ordered_.push_back(std::move(entry));
    }
    FrozenSyntheticStoreRef freeze() const {
        // Copy only immutable owners/index. Builder aliases never reach published slots.
        auto ordered = ImmutableArray<SyntheticRef>::generate(ordered_.size(), [&](size_t i) { return ordered_[i]; });
        return FrozenSyntheticStoreRef(new const FrozenSyntheticStore(entries_, std::move(ordered)));
    }
};
class LayoutAssets {
public:
    const MapVersionRef base;
    const FrozenSyntheticStoreRef synthetic;
    const FrozenStyleRef default_style;
    // The actual geometry document is independent of style-map provenance. A
    // null/empty or unbound legacy map still lays out real DOM nodes.
    const std::shared_ptr<node_identity_s> document_lifetime;
    const uint64_t document_structure_epoch;
    LayoutAssets(MapVersionRef version, FrozenSyntheticStoreRef overlay, FrozenStyleRef defaults,
        std::shared_ptr<node_identity_s> document, uint64_t structure_epoch)
        : base(std::move(version)), synthetic(std::move(overlay)), default_style(std::move(defaults)),
          document_lifetime(std::move(document)), document_structure_epoch(structure_epoch) {}
    LayoutAssets(MapVersionRef version, FrozenSyntheticStoreRef overlay, FrozenStyleRef defaults)
        : LayoutAssets(version, std::move(overlay), std::move(defaults),
            version ? version->document_lifetime() : nullptr, version ? version->structure_epoch() : 0) {}
    bool structure_valid() const noexcept {
        return aether::style::structure_valid(base.get()) &&
            (!document_lifetime || (document_lifetime->alive &&
                document_lifetime->structure_epoch == document_structure_epoch));
    }
};
using LayoutAssetsRef = std::shared_ptr<const LayoutAssets>;
} // namespace aether::layout
