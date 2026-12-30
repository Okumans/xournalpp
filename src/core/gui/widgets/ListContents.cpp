#include "ListContents.h"

#include <algorithm>  // for find_if, lower_bound, reverse
#include <utility>    // for exchange, move, pair

#include "util/Util.h"  // for npos

namespace xoj::gui {

void ListContents::setRows(std::vector<ListRow> newRows, size_t newNotShown) {
    rows = std::move(newRows);
    notShown = newNotShown;
    places.clear();
    for (size_t i = 0; i < rows.size(); ++i) {
        places.emplace(rows[i].id, i);
    }
    if (!find(selected)) {
        selected.clear();
    }
    tell();
}

std::optional<size_t> ListContents::find(const std::string& id) const {
    const auto it = places.find(id);
    return it == places.end() ? std::nullopt : std::optional(it->second);
}

void ListContents::select(const std::string& id) {
    selected = find(id) ? id : "";
    toShow = selected;
    tell();
}

std::string ListContents::takeRowToShow() { return std::exchange(toShow, {}); }

void ListContents::tell() const {
    if (changed) {
        changed();
    }
}

namespace {
struct Pair {
    size_t oldPlace;
    size_t newPlace;
};

/// The longest sequence of rows which have the same order in both lists
std::vector<Pair> findStaying(const std::vector<std::optional<size_t>>& oldPlaces) {
    std::vector<size_t> ends;  // Of the best sequence of each length: the new place of its last row
    std::vector<size_t> before(oldPlaces.size(), npos);
    for (size_t i = 0; i < oldPlaces.size(); ++i) {
        if (!oldPlaces[i]) {
            continue;
        }
        const auto end = std::lower_bound(ends.begin(), ends.end(), *oldPlaces[i],
                                          [&](size_t place, size_t old) { return *oldPlaces[place] < old; });
        if (end != ends.begin()) {
            before[i] = *(end - 1);
        }
        if (end == ends.end()) {
            ends.push_back(i);
        } else {
            *end = i;
        }
    }
    std::vector<Pair> staying;
    for (size_t i = ends.empty() ? npos : ends.back(); i != npos; i = before[i]) {
        staying.push_back({*oldPlaces[i], i});
    }
    std::reverse(staying.begin(), staying.end());
    return staying;
}

std::vector<ListChange> changesAround(const std::vector<Pair>& staying, size_t oldCount, size_t newCount) {
    std::vector<ListChange> changes;
    size_t at = 0;
    size_t newAt = 0;
    const auto addUpTo = [&](size_t oldEnd, size_t newEnd) {
        if (oldEnd > at || newEnd > newAt) {
            changes.push_back({at, oldEnd - at, newAt, newEnd - newAt});
        }
        at = oldEnd + 1;
        newAt = newEnd + 1;
    };
    for (const Pair& row: staying) {
        addUpTo(row.oldPlace, row.newPlace);
    }
    addUpTo(oldCount, newCount);
    return changes;
}
}  // namespace

std::vector<ListChange> findListChanges(size_t oldCount, const std::vector<std::optional<size_t>>& oldPlaces,
                                        size_t maxChanges, std::optional<size_t> anchor) {
    auto changes = changesAround(findStaying(oldPlaces), oldCount, oldPlaces.size());
    if (changes.size() > maxChanges) {
        std::vector<Pair> kept;
        const auto place = anchor ? std::find(oldPlaces.begin(), oldPlaces.end(), anchor) : oldPlaces.end();
        if (place != oldPlaces.end()) {
            kept.push_back({*anchor, static_cast<size_t>(place - oldPlaces.begin())});
        }
        changes = changesAround(kept, oldCount, oldPlaces.size());
    }
    return changes;
}

}  // namespace xoj::gui
