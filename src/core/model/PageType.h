/*
 * Xournal++
 *
 * Paper background type
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>   // for string
#include <utility>  // for move

/**
 * What is behind the layers, apart from its colour, PDF page and picture: a pattern, a PDF page or a picture, said by
 * the name it has in the file.
 */
class PageType {
public:
    static constexpr const char* PLAIN = "plain";
    static constexpr const char* LINED = "lined";
    static constexpr const char* PDF = ":pdf";
    static constexpr const char* IMAGE = ":image";

    PageType() = default;
    explicit PageType(std::string id, std::string config = {}): id(std::move(id)), config(std::move(config)) {}

    bool operator==(const PageType& other) const = default;

    bool isPdfPage() const { return id == PDF; }
    bool isImagePage() const { return id == IMAGE; }
    /// A PDF page or a picture: no pattern
    bool isSpecial() const { return isPdfPage() || isImagePage(); }

    /// The style in the file. PDF and IMAGE, or a pattern (view/background/PagePattern.h) which need not be there
    std::string id = LINED;

    /// Arguments for the pattern
    std::string config;
};
