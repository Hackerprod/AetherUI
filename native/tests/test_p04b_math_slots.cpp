// P0-04b: the typed marker of a percentage-bearing math length (css/math_slots.h) round-trips and rejects look-alikes.
#include "../src/css/math_slots.h"
#include <cstdio>
#include <cstdlib>

using namespace aether::css;
static int checks = 0;
static void require(bool ok, const char* message) {
    ++checks;
    if (!ok) { std::fprintf(stderr, "FAIL p04b-math-slots: %s\n", message); std::exit(1); }
}

int main() {
    for (uint8_t i = 1; i < static_cast<uint8_t>(math_slot::count); ++i) {
        const auto slot = static_cast<math_slot>(i);
        const auto marker = math_marker(slot);
        require(math_marker_slot(marker) == slot, "marker round trip");
        require(std::isnan(marker.value), "marker value is NaN");
        require(math_slot_from_name(math_slot_name(slot)) == slot, "name round trip");
        auto bad = marker; bad.linear_rem = 1.f; require(math_marker_slot(bad) == math_slot::none, "rem rejects");
        bad = marker; bad.linear_vw = 1.f; require(math_marker_slot(bad) == math_slot::none, "vw rejects");
        bad = marker; bad.linear_vh = 1.f; require(math_marker_slot(bad) == math_slot::none, "vh rejects");
        bad = marker; bad.linear_percent = 2.f; require(math_marker_slot(bad) == math_slot::none, "percent != 1 rejects");
        bad = marker; bad.value = 0.f; require(math_marker_slot(bad) == math_slot::none, "finite value rejects");
        bad = marker; bad.unit = AETHER_CSS_UNIT_PX; require(math_marker_slot(bad) == math_slot::none, "px unit rejects");
        bad = marker; bad.linear_em = marker.linear_em + .5f; require(math_marker_slot(bad) == math_slot::none, "fractional slot rejects");
    }
    auto none = math_marker(math_slot::width); none.linear_em = 0.f;
    require(math_marker_slot(none) == math_slot::none, "slot 0 is not a marker");
    none.linear_em = static_cast<float>(static_cast<uint8_t>(math_slot::count));
    require(math_marker_slot(none) == math_slot::none, "slot count is not a marker");
    require(math_marker_slot(aether_css_length_zero()) == math_slot::none, "plain zero is not a marker");
    require(math_slot_from_name("padding-left") == math_slot::none && math_slot_from_name(nullptr) == math_slot::none, "unknown names");
    std::printf("PASS p04b math slots (%d checks)\n", checks);
    return 0;
}
