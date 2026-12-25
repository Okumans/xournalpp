/*
 * Xournal++
 *
 * Attributes of a file which this version does not know
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>   // for unique_ptr
#include <string>   // for string
#include <utility>  // for pair
#include <vector>   // for vector

namespace xoj {

/**
 * Attributes of a tag of a .xopp file which this version does not know, in the order of the file. They are kept on what
 * the tag stands for (element, layer, page, background, document) and written back as they are. A later version, or a
 * plugin, finds its data again after the file was edited here.
 *
 * Nearly everything has none: it then costs one pointer.
 */
class Extras {
public:
    /// Name and value
    using List = std::vector<std::pair<std::string, std::string>>;

    Extras() = default;
    explicit Extras(List list);
    Extras(const Extras& other);
    Extras& operator=(const Extras& other);
    Extras(Extras&&) noexcept = default;
    Extras& operator=(Extras&&) noexcept = default;
    ~Extras() = default;

    bool empty() const { return !list; }
    const List& get() const;

private:
    std::unique_ptr<const List> list;  ///< nullptr rather than an empty list
};

}  // namespace xoj
