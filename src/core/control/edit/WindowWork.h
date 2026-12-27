/*
 * Xournal++
 *
 * What the user is doing in the main window
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "WorkInProgress.h"  // for WorkInProgress

class Control;

namespace xoj::edit {

/// Without a window yet, nobody does anything
class WindowWork: public WorkInProgress {
public:
    explicit WindowWork(Control& control): control(control) {}

    bool isGestureHoldingElements() const override;
    std::optional<OpenText> getOpenText() const override;
    std::function<void()> keepSelection(const std::vector<PageRef>& pages) override;

private:
    Control& control;
};

}  // namespace xoj::edit
