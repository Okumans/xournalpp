/*
 * Xournal++
 *
 * Namespace for view related classes
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <vector>

#include <gtk/gtk.h>

#include "util/Rectangle.h"
#include "util/raii/CairoWrappers.h"

#include "HighlightsDrawn.h"  // for HighlightsDrawn

class Element;

namespace xoj {
namespace view {

enum NonAudioTreatment : bool { FADE_OUT_NON_AUDIO_ = true, NORMAL_NON_AUDIO = false };
enum EditionTreatment : bool { SHOW_CURRENT_EDITING = true, HIDE_CURRENT_EDITING = false };
enum ColorTreatment : bool { COLORBLIND = true, NORMAL_COLOR = false };

struct MediaRenderOverride {
    const void* element = nullptr;     ///< const Image*
    const void* payloadPtr = nullptr;  ///< Image::getSharedData().get() for ABA validation
    std::weak_ptr<const std::string> payloadWeak;
    xoj::util::Rectangle<double> bounds{};
    bool skipInStaticTile = false;  ///< True while composited via GPU GdkTexture overlay
    xoj::util::raii::CairoSurfaceSPtr frame;
};

struct LinkMarks;
class HiddenElements;

class Context {
public:
    cairo_t* cr;
    NonAudioTreatment fadeOutNonAudio;
    EditionTreatment showCurrentEdition;
    ColorTreatment noColor;
    cairo_operator_t highlighterOperator = CAIRO_OPERATOR_MULTIPLY;
    int dpiScale = 1;
    const std::vector<MediaRenderOverride>* mediaOverrides = nullptr;
    const LinkMarks* linkMarks = nullptr;  ///< null: links look like anything else
    const HiddenElements* hidden = nullptr;  ///< null: nothing is left out
    /// What this context has drawn, across layers: a highlighter drawn later darkens where it lies over it
    mutable HighlightsDrawn highlights{};

    /// @param highlighterOperator that of the page which is drawn on (XojPage::getHighlighterOperator()): multiply
    /// hides a highlighter on a dark page
    static Context createDefault(cairo_t* cr, cairo_operator_t highlighterOperator, int dpiScale = 1) {
        return {cr, NORMAL_NON_AUDIO, HIDE_CURRENT_EDITING, NORMAL_COLOR, highlighterOperator, dpiScale, nullptr};
    }
    static Context createColorBlind(cairo_t* cr, int dpiScale = 1) {
        return {cr, NORMAL_NON_AUDIO, HIDE_CURRENT_EDITING, COLORBLIND, CAIRO_OPERATOR_MULTIPLY, dpiScale, nullptr};
    }
};

class HoverHighlight;

class ElementView {
public:
    virtual ~ElementView() = default;
    virtual void draw(const Context& ctx) const = 0;

    /// Dispatch directly onto the stack-allocated concrete view for `e` without heap allocation.
    static void drawElement(const Element* e, const Context& ctx);

    /// Build an immutable hover highlight snapshot for `e`, or nullptr if `e` is null or invisible.
    static std::unique_ptr<HoverHighlight> createHoverHighlight(const Element* e);
};

class TexImageView;
class ImageView;
class ShapeView;
class StrokeView;
class TextView;
class LinkView;

constexpr double OPACITY_NO_AUDIO = 0.3;
};  // namespace view
};  // namespace xoj
