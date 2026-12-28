/*
 * Xournal++
 *
 * The patterns of paper: ruled, graph, dotted and so on. A pattern says how it is drawn, where the pen snaps, what it
 * is called in the files and in the menu, and whether Xournal knows it. A page holds the name in the file
 * (PageType::id), so a pattern which is not there costs nothing but its drawing: the page is drawn plain and keeps the
 * name. PDF and picture backgrounds are no patterns, they carry data.
 *
 * A new pattern is one class and its registration: a row in the table of PagePattern.cpp, or one call of
 * registerPagePattern().
 *
 * Patterns are drawn on render, export and print threads: they keep nothing between two drawings. The table is behind a
 * lock, and whoever draws holds the pattern, so it may be removed meanwhile.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>   // for function
#include <memory>       // for shared_ptr
#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

#include <cairo.h>  // for cairo_t

#include "util/Color.h"         // for Color
#include "util/Registration.h"  // for Registration

#include "SnapGrid.h"  // for SnapGrid

class BackgroundConfig;
class PageType;

namespace xoj::view {

/// What a pattern draws on. It fills the clip of the context
struct PatternArea {
    double width;  ///< of the page
    double height;
    Color background;              ///< of the paper
    double lineWidthFactor = 1.0;  ///< thicker lines in small previews
};

class PagePattern {
public:
    PagePattern() = default;
    PagePattern(const PagePattern&) = delete;
    PagePattern& operator=(const PagePattern&) = delete;
    virtual ~PagePattern() = default;

    /// The `style` in the file, and the name for scripts. The same for as long as the pattern exists
    virtual std::string_view id() const = 0;
    /// In the menu, translated
    virtual std::string name() const = 0;
    /// Paints the paper and the pattern
    virtual void draw(cairo_t* cr, const PatternArea& area, const BackgroundConfig& config) const = 0;
    virtual SnapGrid snapGrid(double pageWidth, double pageHeight, const BackgroundConfig& config) const { return {}; }
    /// Else the export for Xournal writes plain paper
    virtual bool knownToXournal() const { return false; }
    /// Nothing but the paper: there is nothing to draw while a page is loading
    virtual bool isBlank() const { return false; }
};

/// The patterns of the application in the order of the menu, then the registered ones
std::vector<std::shared_ptr<const PagePattern>> pagePatterns();
/// Null if there is none of this id
std::shared_ptr<const PagePattern> findPagePattern(std::string_view id);
/// Whether it is one of the application's own, which the file of the menu's entries knows
bool isBuiltinPagePattern(std::string_view id);

/**
 * The pattern is there until the result is destroyed. On the UI thread, both.
 *
 * std::nullopt if the id is taken or cannot be the style of a file: empty, not text, starting with ':' (the words of
 * the file), or too long to be read again.
 */
[[nodiscard]] std::optional<xoj::util::Registration> registerPagePattern(std::shared_ptr<const PagePattern> pattern);

/// Is called with the id of a pattern which was added or removed, until the result is destroyed. On the UI thread
[[nodiscard]] xoj::util::Registration listenPagePatterns(std::function<void(std::string_view id)> changed);

/// The id of a page type for a name which a person or a script wrote: a pattern, ":pdf", ":image", or ":copy", which
/// was once written by mistake and stands for plain
std::optional<std::string> findPageStyle(std::string_view name);
/// The same, with a warning and plain for a name nobody knows
std::string pageStyleNamed(std::string_view name);
/// What the program shows of a page type: the id, or "plain" if it is a pattern which is not there
std::string shownPageStyle(const PageType& type);

}  // namespace xoj::view
