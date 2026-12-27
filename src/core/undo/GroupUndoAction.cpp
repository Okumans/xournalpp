#include "GroupUndoAction.h"

#include <algorithm>  // for none_of
#include <ranges>     // for reverse
#include <utility>    // for move

#include "undo/UndoAction.h"  // for UndoAction

GroupUndoAction::GroupUndoAction(std::string description):
        UndoAction("GroupUndoAction"), description(std::move(description)) {}

void GroupUndoAction::addAction(std::unique_ptr<UndoAction> action) { actions.push_back(std::move(action)); }

auto GroupUndoAction::getPages() -> std::vector<PageRef> {
    std::vector<PageRef> pages;

    for (std::unique_ptr<UndoAction>& a: actions) {
        for (PageRef addPage: a->getPages()) {
            if (!addPage) {
                continue;
            }

            if (std::none_of(pages.begin(), pages.end(), [&](const PageRef& p) { return addPage == p; })) {
                pages.push_back(addPage);
            }
        }
    }

    return pages;
}

void GroupUndoAction::prepare(Control* control) {
    for (auto& action: actions) {
        action->prepare(control);
    }
}

auto GroupUndoAction::repeat(const DocumentWrite& write) -> bool {
    bool result = true;
    for (auto& action: actions) {
        result = action->repeat(write) && result;
    }
    this->takenBack = false;
    return result;
}

auto GroupUndoAction::takeBack(const DocumentWrite& write) -> bool {
    bool result = true;
    for (auto& action: actions | std::views::reverse) {
        result = action->takeBack(write) && result;
    }
    this->takenBack = true;
    return result;
}

void GroupUndoAction::tell(Control* control) {
    // In the order in which they were done
    if (this->takenBack) {
        for (auto& action: actions | std::views::reverse) {
            action->tell(control);
        }
    } else {
        for (auto& action: actions) {
            action->tell(control);
        }
    }
}

auto GroupUndoAction::getText() -> std::string {
    if (!description.empty()) {
        return description;
    }
    if (actions.empty()) {
        return "!! NOTHING !!";
    }

    return actions[0]->getText();
}
