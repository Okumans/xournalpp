/*
 * Xournal++
 *
 * Undo action for arbitrary single- or multi-page reordering
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <string>   // for string
#include <utility>  // for pair
#include <vector>   // for vector

#include "UndoAction.h"  // for UndoAction

class Control;

class MovePagesUndoAction: public UndoAction {
public:
    /// forwardMoves is the exact ordered sequence of single-page (from, to) moves passed to Document::movePage.
    /// Playing them forward implements redo(); playing (to, from) in reverse implements undo().
    MovePagesUndoAction(std::vector<std::pair<size_t, size_t>> forwardMoves, size_t pageCountMoved);
    ~MovePagesUndoAction() override = default;

public:
    /// Compute the exact sequence of single-page (from, to) moves that moves sortedOldIndices as a contiguous block
    /// before insertBeforeIndex. Returns empty vector if the operation is a no-op.
    static std::vector<std::pair<size_t, size_t>> computeMoves(const std::vector<size_t>& sortedOldIndices,
                                                               size_t insertBeforeIndex, size_t totalPageCount);

    bool undo(Control* control) override;
    bool redo(Control* control) override;
    std::string getText() override;

private:
    std::vector<std::pair<size_t, size_t>> forwardMoves;
    size_t pageCountMoved = 0;
};
