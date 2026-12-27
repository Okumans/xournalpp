#include "MovePagesUndoAction.h"

#include <algorithm>
#include <mutex>

#include "control/Control.h"
#include "control/ScrollHandler.h"
#include "control/pages/PageController.h"
#include "model/Document.h"
#include "util/Util.h"
#include "util/i18n.h"

MovePagesUndoAction::MovePagesUndoAction(std::vector<std::pair<size_t, size_t>> forwardMoves, size_t pageCountMoved):
        UndoAction("MovePagesUndoAction"), forwardMoves(std::move(forwardMoves)), pageCountMoved(pageCountMoved) {}

auto MovePagesUndoAction::computeMoves(const std::vector<size_t>& sortedOldIndices, size_t insertBeforeIndex,
                                       size_t totalPageCount) -> std::vector<std::pair<size_t, size_t>> {
    if (sortedOldIndices.empty() || insertBeforeIndex > totalPageCount) {
        return {};
    }

    std::vector<size_t> left;
    std::vector<size_t> right;
    for (size_t idx: sortedOldIndices) {
        if (idx >= totalPageCount) {
            return {};
        }
        if (idx < insertBeforeIndex) {
            left.push_back(idx);
        } else {
            right.push_back(idx);
        }
    }

    std::vector<std::pair<size_t, size_t>> moves;
    moves.reserve(left.size() + right.size());

    // Left items move right to [insertBeforeIndex - left.size(), insertBeforeIndex - 1] from highest to lowest.
    for (size_t i = 0; i < left.size(); ++i) {
        const size_t from = left[left.size() - 1 - i];
        const size_t to = insertBeforeIndex - 1 - i;
        if (from != to) {
            moves.emplace_back(from, to);
        }
    }

    // Right items move left to [insertBeforeIndex, insertBeforeIndex + right.size() - 1] from lowest to highest.
    for (size_t i = 0; i < right.size(); ++i) {
        const size_t from = right[i];
        const size_t to = insertBeforeIndex + i;
        if (from != to) {
            moves.emplace_back(from, to);
        }
    }

    return moves;
}

auto MovePagesUndoAction::undo(Control* control) -> bool {
    Document* doc = control->getDocument();
    const PageRef activePage = control->getCurrentPage();

    {
        std::unique_lock<Document> lock(*doc);
        for (auto it = this->forwardMoves.rbegin(); it != this->forwardMoves.rend(); ++it) {
            doc->movePage(it->second, it->first);
        }
    }

    for (auto it = this->forwardMoves.rbegin(); it != this->forwardMoves.rend(); ++it) {
        control->firePageMoved(it->second, it->first);
    }

    if (activePage) {
        const size_t newIdx = doc->indexOf(activePage);
        if (newIdx != npos) {
            control->firePageSelected(newIdx);
            control->getScrollHandler()->scrollToPage(newIdx);
        }
    }
    control->getPageController().updatePageActions();
    this->undone = true;
    return true;
}

auto MovePagesUndoAction::redo(Control* control) -> bool {
    Document* doc = control->getDocument();
    const PageRef activePage = control->getCurrentPage();

    {
        std::unique_lock<Document> lock(*doc);
        for (const auto& [from, to]: this->forwardMoves) {
            doc->movePage(from, to);
        }
    }

    for (const auto& [from, to]: this->forwardMoves) {
        control->firePageMoved(from, to);
    }

    if (activePage) {
        const size_t newIdx = doc->indexOf(activePage);
        if (newIdx != npos) {
            control->firePageSelected(newIdx);
            control->getScrollHandler()->scrollToPage(newIdx);
        }
    }
    control->getPageController().updatePageActions();
    this->undone = false;
    return true;
}

auto MovePagesUndoAction::getText() -> std::string {
    return this->pageCountMoved > 1 ? _("Move pages") : _("Move page");
}
