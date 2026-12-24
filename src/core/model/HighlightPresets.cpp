#include "HighlightPresets.h"

#include "util/i18n.h"  // for N_

namespace xoj::highlight {

const std::array<Preset, 6>& presets() {
    static constexpr std::array<Preset, 6> PRESETS{{
            {N_("Yellow highlight"), Color(255, 224, 102)},
            {N_("Green highlight"), Color(140, 233, 154)},
            {N_("Blue highlight"), Color(116, 192, 252)},
            {N_("Pink highlight"), Color(250, 162, 193)},
            {N_("Orange highlight"), Color(255, 192, 120)},
            {N_("Purple highlight"), Color(208, 191, 255)},
    }};
    return PRESETS;
}

Color defaultTextColor() {
    Color c = presets().front().color;
    c.alpha = TEXT_ALPHA;
    return c;
}

}  // namespace xoj::highlight
