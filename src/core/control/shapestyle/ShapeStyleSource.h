/*
 * Xournal++
 *
 * What the shape style row reads and writes: implemented by ShapeStyleController, faked in tests
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>       // for array
#include <cstddef>     // for size_t
#include <cstdint>     // for uint8_t
#include <functional>  // for function
#include <optional>    // for optional

#include "control/Tool.h"                        // for Tool
#include "control/shapestyle/ShapeStyleModel.h"  // for RowMode, ShapeStyleSummary, ShapeStyleEdit
#include "model/ShapeTypes.h"                    // for ArrowHead

namespace xoj::shapestyle {

class ShapeStyleSource {
public:
    struct State {
        RowMode mode = RowMode::Hidden;
        ShapeStyleSummary summary;
        /// The head the Shape tool draws (Tool mode only)
        std::optional<ArrowHead> toolHeadStyle;
        /// The fill opacity (0-255) stored in the Shape tool, whether or not it has a fill (Tool mode only)
        std::optional<uint8_t> toolFillAlpha;
        /// Identifies the selected elements (Selection mode only; 0 otherwise). Rebuilding the selection around the
        /// same elements keeps it; selecting other elements changes it.
        size_t targetKey = 0;
        /// The Shape tool thickness per tool size: the width of each of the five sizes (see matchToolSize)
        std::array<double, Tool::toolSizes> widthPresets{};
    };

    virtual ~ShapeStyleSource() = default;

    virtual State state() const = 0;
    virtual void apply(const ShapeStyleEdit& edit) = 0;
    /// A new listener replaces the old one; an empty function unsubscribes
    virtual void setStateListener(std::function<void()> cb) = 0;
};

}  // namespace xoj::shapestyle
