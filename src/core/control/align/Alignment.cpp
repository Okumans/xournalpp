#include "Alignment.h"

#include <algorithm>      // for count_if, iter_swap, max, min_element, sort
#include <cmath>          // for hypot, abs
#include <numeric>        // for iota
#include <unordered_map>  // for unordered_map

#include "model/AlignRole.h"  // for AlignRole
#include "model/Element.h"    // for Element

using xoj::util::Rectangle;

namespace xoj::align {
namespace {

/// Less than this is in place already: what a save and a load can change, and what a move leaves behind
constexpr double IN_PLACE = 1e-3;

double gapBetween(const Rectangle<double>& a, const Rectangle<double>& b) {
    const double dx = std::max({0.0, a.x - (b.x + b.width), b.x - (a.x + a.width)});
    const double dy = std::max({0.0, a.y - (b.y + b.height), b.y - (a.y + a.height)});
    return std::hypot(dx, dy);
}

/// Whether more boxes fit beside each other downwards than to the right
bool isTallerSpread(const std::vector<Rectangle<double>>& boxes, double gap) {
    if (boxes.empty()) {
        return false;
    }
    Rectangle<double> all = boxes.front();
    double widths = 0;
    double heights = 0;
    for (const auto& box: boxes) {
        all.unite(box);
        widths += box.width + gap;
        heights += box.height + gap;
    }
    return all.height * widths > all.width * heights;
}

/**
 * The sets of boxes which are linked by gaps below a distance. A sweep along the direction in which the boxes are
 * spread out most: a box is compared only with those which reach as far as it begins, and with each of them once.
 */
class Joiner {
public:
    Joiner(const std::vector<Rectangle<double>>& boxes, const std::vector<int>& groups, double gap):
            parent(boxes.size()) {
        std::iota(parent.begin(), parent.end(), size_t{0});
        const bool down = isTallerSpread(boxes, gap);
        const auto begin = [&](size_t i) { return down ? boxes[i].y : boxes[i].x; };
        const auto end = [&](size_t i) { return begin(i) + (down ? boxes[i].height : boxes[i].width); };

        std::vector<size_t> inOrder = parent;
        std::sort(inOrder.begin(), inOrder.end(), [&](size_t a, size_t b) { return begin(a) < begin(b); });
        std::vector<size_t> near;
        for (size_t i: inOrder) {
            std::erase_if(near, [&](size_t j) { return end(j) + gap <= begin(i); });
            for (size_t j: near) {
                if (groups[i] == groups[j] && gapBetween(boxes[i], boxes[j]) < gap) {
                    parent[find(i)] = find(j);
                }
            }
            near.push_back(i);
        }
    }

    size_t find(size_t i) {
        while (parent[i] != i) {
            i = parent[i] = parent[parent[i]];
        }
        return i;
    }

private:
    std::vector<size_t> parent;
};

}  // namespace

std::vector<AlignUnit> unitsOf(std::span<Element* const> selected, double handwritingGap) {
    std::vector<AlignUnit> units;
    std::vector<Element*> joining;
    std::vector<Rectangle<double>> boxes;
    std::vector<int> groups;
    std::vector<size_t> at;  ///< where the unit of each joining element goes: after those before it
    for (Element* e: selected) {
        const AlignRole role = e->alignRole();
        switch (role.kind) {
            case AlignRole::Kind::FOLLOWS:
                break;
            case AlignRole::Kind::MOVES:
            case AlignRole::Kind::STAYS:
                units.push_back({{e}, e->getSnappedBounds(), role.kind == AlignRole::Kind::MOVES});
                break;
            case AlignRole::Kind::JOINS:
                joining.push_back(e);
                boxes.push_back(e->getSnappedBounds());
                groups.push_back(role.group);
                at.push_back(units.size());
                break;
        }
    }

    Joiner joiner(boxes, groups, handwritingGap);
    std::vector<AlignUnit> handwriting;
    std::vector<size_t> before;  ///< of each handwriting unit
    std::unordered_map<size_t, size_t> unitOfRoot;
    for (size_t i = 0; i < joining.size(); ++i) {
        const auto [it, fresh] = unitOfRoot.try_emplace(joiner.find(i), handwriting.size());
        if (fresh) {
            handwriting.push_back({{joining[i]}, boxes[i]});
            before.push_back(at[i]);
        } else {
            AlignUnit& unit = handwriting[it->second];
            unit.elements.push_back(joining[i]);
            unit.bounds.unite(boxes[i]);
        }
    }

    std::vector<AlignUnit> result;
    result.reserve(units.size() + handwriting.size());
    size_t next = 0;
    for (size_t i = 0; i <= units.size(); ++i) {
        for (; next < handwriting.size() && before[next] == i; ++next) {
            result.push_back(std::move(handwriting[next]));
        }
        if (i < units.size()) {
            result.push_back(std::move(units[i]));
        }
    }
    return result;
}

std::optional<Rectangle<double>> boundsOf(std::span<const AlignUnit> units) {
    std::optional<Rectangle<double>> result;
    for (const AlignUnit& unit: units) {
        if (result) {
            result->unite(unit.bounds);
        } else {
            result = unit.bounds;
        }
    }
    return result;
}

std::vector<Move> align(std::span<const AlignUnit> units, AlignEdge edge, const Rectangle<double>& target,
                        std::optional<size_t> stays) {
    const bool horizontal =
            edge == AlignEdge::LEFT || edge == AlignEdge::CENTER || edge == AlignEdge::RIGHT || edge == AlignEdge::BOTH;
    const bool vertical =
            edge == AlignEdge::TOP || edge == AlignEdge::MIDDLE || edge == AlignEdge::BOTTOM || edge == AlignEdge::BOTH;
    // Where on a box the line is: 0 at the start, 1 at the end
    const double fx = edge == AlignEdge::LEFT ? 0 : edge == AlignEdge::RIGHT ? 1 : 0.5;
    const double fy = edge == AlignEdge::TOP ? 0 : edge == AlignEdge::BOTTOM ? 1 : 0.5;

    std::vector<Move> moves;
    for (size_t i = 0; i < units.size(); ++i) {
        const AlignUnit& unit = units[i];
        if (!unit.movable || i == stays) {
            continue;
        }
        const auto& b = unit.bounds;
        double dx = horizontal ? target.x + fx * target.width - (b.x + fx * b.width) : 0;
        double dy = vertical ? target.y + fy * target.height - (b.y + fy * b.height) : 0;
        dx = std::abs(dx) < IN_PLACE ? 0 : dx;
        dy = std::abs(dy) < IN_PLACE ? 0 : dy;
        if (dx != 0 || dy != 0) {
            moves.push_back({i, dx, dy});
        }
    }
    return moves;
}

bool canSpaceEvenly(std::span<const AlignUnit> units) {
    return std::count_if(units.begin(), units.end(), [](const AlignUnit& u) { return u.movable; }) >= 3;
}

std::vector<Move> spaceEvenly(std::span<const AlignUnit> units, SpaceAxis axis) {
    if (!canSpaceEvenly(units)) {
        return {};
    }
    const bool across = axis == SpaceAxis::ACROSS;
    const auto size = [&](size_t i) { return across ? units[i].bounds.width : units[i].bounds.height; };
    const auto start = [&](size_t i) { return across ? units[i].bounds.x : units[i].bounds.y; };
    const auto end = [&](size_t i) { return start(i) + size(i); };

    std::vector<size_t> row;
    for (size_t i = 0; i < units.size(); ++i) {
        if (units[i].movable) {
            row.push_back(i);
        }
    }
    // The outermost are those at the edges of the selection, the others lie between them in the order of their centres
    std::iter_swap(row.begin(), std::ranges::min_element(row, {}, start));
    std::iter_swap(row.end() - 1,
                   std::max_element(row.begin() + 1, row.end(), [&](size_t a, size_t b) { return end(a) < end(b); }));
    std::stable_sort(row.begin() + 1, row.end() - 1,
                     [&](size_t a, size_t b) { return start(a) + end(a) < start(b) + end(b); });

    double gap = start(row.back()) - end(row.front());
    for (size_t k = 1; k + 1 < row.size(); ++k) {
        gap -= size(row[k]);
    }
    gap /= static_cast<double>(row.size() - 1);

    std::vector<Move> moves;
    double at = end(row.front()) + gap;
    for (size_t k = 1; k + 1 < row.size(); ++k) {
        const double d = at - start(row[k]);
        if (std::abs(d) >= IN_PLACE) {
            moves.push_back({row[k], across ? d : 0, across ? 0 : d});
        }
        at += size(row[k]) + gap;
    }
    return moves;
}

}  // namespace xoj::align
