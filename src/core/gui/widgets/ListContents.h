/*
 * Xournal++
 *
 * The rows of a RowList. They are there without a widget too
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>        // for size_t
#include <functional>     // for function
#include <optional>       // for optional
#include <string>         // for string
#include <unordered_map>  // for unordered_map
#include <vector>         // for vector

namespace xoj::gui {

/// All texts are plain text of one line, valid UTF-8
struct ListRow {
    std::string id;  ///< Not empty, once in a list
    std::string label;
    std::string description;      ///< A second line. May be empty, as the two below
    std::string suffix;           ///< At the end of the row
    std::string icon;             ///< The name of an icon, or the absolute path of an image
    std::optional<bool> checked;  ///< Set: the row has a box

    bool operator==(const ListRow&) const = default;
};

class ListContents final {
public:
    /// The marked row stays marked if there is still one with its id
    /// @param notShown how many more there would be
    void setRows(std::vector<ListRow> newRows, size_t notShown = 0);
    const std::vector<ListRow>& getRows() const { return rows; }
    size_t getNotShown() const { return notShown; }

    std::optional<size_t> find(const std::string& id) const;

    /// The id of the marked row. Empty: there is none
    const std::string& getSelected() const { return selected; }
    /// The user has marked it. Nobody is told
    void noteSelected(const std::string& id) { selected = id; }
    /// Marks the row and brings it into sight. Empty, or an id which is not there: none
    void select(const std::string& id);
    /// The row which is to be brought into sight, once. Empty: none
    std::string takeRowToShow();

    /// Who shows them. There is one widget at most
    std::function<void()> changed;

private:
    void tell() const;

    std::vector<ListRow> rows;
    std::unordered_map<std::string, size_t> places;  ///< of `rows`, by id
    size_t notShown = 0;
    std::string selected;
    std::string toShow;
};

/// `count` of the old rows from `at` on are replaced by `newCount` of the new ones from `newAt` on
struct ListChange {
    size_t at;
    size_t count;
    size_t newAt;
    size_t newCount;

    bool operator==(const ListChange&) const = default;
};

/**
 * What has to be replaced to get the new list. As many rows as possible stay where they are, so that the list keeps its
 * place on the screen.
 *
 * @param oldPlaces for each new row, its place in the old list, if it was there
 * @param maxChanges with more of them, few large ones are made
 * @param anchor the place of an old row which should stay in that case
 * @return from the first to the last
 */
std::vector<ListChange> findListChanges(size_t oldCount, const std::vector<std::optional<size_t>>& oldPlaces,
                                        size_t maxChanges, std::optional<size_t> anchor);

}  // namespace xoj::gui
