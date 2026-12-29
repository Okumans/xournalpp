/*
 * Xournal++
 *
 * How an element behaves when a selection is aligned
 *
 * @license GNU GPLv2 or later
 */

#pragma once

struct AlignRole {
    enum class Kind {
        MOVES,    ///< is lined up by itself
        STAYS,    ///< counts for the bounds, but is not moved
        FOLLOWS,  ///< is led by other elements: it neither counts nor is moved
        JOINS     ///< is lined up together with its neighbours of the same group (handwriting)
    };
    Kind kind = Kind::MOVES;
    int group = 0;  ///< JOINS: only elements with the same group join
};
