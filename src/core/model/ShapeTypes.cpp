#include "ShapeTypes.h"

#include <array>    // for array
#include <cstddef>  // for size_t
#include <random>   // for mt19937_64, random_device
#include <utility>  // for pair

namespace {
template <typename E, size_t N>
std::string_view enumToString(const std::array<std::pair<E, std::string_view>, N>& table, E v) {
    for (const auto& [e, s]: table) {
        if (e == v) {
            return s;
        }
    }
    return {};
}

template <typename E, size_t N>
std::optional<E> enumFromString(const std::array<std::pair<E, std::string_view>, N>& table, std::string_view str) {
    for (const auto& [e, s]: table) {
        if (s == str) {
            return e;
        }
    }
    return std::nullopt;
}

constexpr std::array<std::pair<ShapeKind, std::string_view>, SHAPE_KIND_COUNT> kKinds{
        {{ShapeKind::Rectangle, "rectangle"},
         {ShapeKind::Diamond, "diamond"},
         {ShapeKind::Ellipse, "ellipse"},
         {ShapeKind::Line, "line"},
         {ShapeKind::Arrow, "arrow"}}};
/// Every kind has its name, at the index of the kind: a kind added to the enum without an entry fails to build
constexpr bool kindNamesAreComplete() {
    for (std::size_t i = 0; i < kKinds.size(); ++i) {
        if (kKinds[i].first != static_cast<ShapeKind>(i) || kKinds[i].second.empty()) {
            return false;
        }
    }
    return true;
}
static_assert(kindNamesAreComplete(), "kKinds needs one named entry per ShapeKind, in the order of the enum");

constexpr std::array<std::pair<ShapeCorners, std::string_view>, 2> kCorners{
        {{ShapeCorners::Sharp, "sharp"}, {ShapeCorners::Round, "round"}}};
constexpr std::array<std::pair<PathMode, std::string_view>, 2> kPathModes{
        {{PathMode::Sharp, "sharp"}, {PathMode::Curved, "curved"}}};
constexpr std::array<std::pair<ArrowHead, std::string_view>, 5> kHeads{{{ArrowHead::None, "none"},
                                                                        {ArrowHead::Arrow, "arrow"},
                                                                        {ArrowHead::Triangle, "triangle"},
                                                                        {ArrowHead::Dot, "dot"},
                                                                        {ArrowHead::Bar, "bar"}}};
}  // namespace

std::string_view toString(ShapeKind k) { return enumToString(kKinds, k); }
std::optional<ShapeKind> shapeKindFromString(std::string_view s) { return enumFromString(kKinds, s); }
std::string_view toString(ShapeCorners c) { return enumToString(kCorners, c); }
std::optional<ShapeCorners> shapeCornersFromString(std::string_view s) { return enumFromString(kCorners, s); }
std::string_view toString(PathMode m) { return enumToString(kPathModes, m); }
std::optional<PathMode> pathModeFromString(std::string_view s) { return enumFromString(kPathModes, s); }
std::string_view toString(ArrowHead h) { return enumToString(kHeads, h); }
std::optional<ArrowHead> arrowHeadFromString(std::string_view s) { return enumFromString(kHeads, s); }

ShapeId newShapeId() {
    static std::mt19937_64 engine{std::random_device{}()};
    ShapeId id = 0;
    while (id == 0) {
        id = engine();
    }
    return id;
}
