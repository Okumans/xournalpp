/*
 * Xournal++
 *
 * Attributes of a file which this version does not know
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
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

    // How much of it is read from a file, which may hold anything. Whoever adds to it here keeps to the same
    static constexpr size_t MAX_COUNT = 64;  ///< on one tag
    static constexpr size_t MAX_NAME_BYTES = 256;
    static constexpr size_t MAX_VALUE_BYTES = 64 * 1024;
    static constexpr size_t MAX_BYTES_PER_DOCUMENT = 32 * 1024 * 1024;

    Extras() = default;
    explicit Extras(List list);
    Extras(const Extras& other);
    Extras& operator=(const Extras& other);
    Extras(Extras&&) noexcept = default;
    Extras& operator=(Extras&&) noexcept = default;
    ~Extras() = default;

    bool empty() const { return !list; }
    const List& get() const;

    friend bool operator==(const Extras& a, const Extras& b) { return a.get() == b.get(); }

private:
    std::unique_ptr<const List> list;  ///< nullptr rather than an empty list
};

}  // namespace xoj
