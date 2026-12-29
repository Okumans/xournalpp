/*
 * Xournal++
 *
 * The window as the tool and style commands see it
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <vector>  // for vector

#include "control/toolstyle/ToolUi.h"  // for ToolUi

class Control;

/// Asks the window each time: it may not be there yet, or any more
class WindowToolUi final: public ToolUi {
public:
    explicit WindowToolUi(Control& control);

    bool hasActions() const override;
    void setActionVariant(Action action, GVariant* state) override;
    void setActionEnabled(Action action, bool enabled) override;
    void updateToolStatus() override;
    void updateStyleBars() override;
    void updateCursor() override;
    bool hasCanvas() const override;
    EditSelection* selection() const override;
    TextEditor* textEditor() const override;
    void clearSelection() override;
    void clearSelectionEndText() override;
    void selectElement(const PageRef& page, Layer* layer, Element* element) override;
    void cancelToolInput() override;
    void dropGesturesOf(const xoj::canvastool::CanvasTool& tool) override;
    void endTextAllPages() override;
    void endLinkAllPages() override;
    void endSplineAllPages() override;
    void resetShapeRecognizers() override;
    void reorderSelection(xoj::stylebar::OrderChange change) override;
    xoj::align::AlignOffer alignOffer() const override;
    void align(const xoj::align::AlignCommand& command) override;
    void reselect() override;
    void recolorLater(const PageRef& page, std::vector<const Element*> elements, Color color,
                      xoj::util::GObjectSPtr<GCancellable> cancellable) override;
    void showError(const std::string& message) override;

private:
    Control& control;
};
