/*
 * Xournal++
 *
 * The parts of a Markdown text as widgets: paragraphs, points of lists, code boxes
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include <gtk/gtk.h>  // for GtkWidget

#include "util/Markdown.h"          // for Part
#include "util/raii/GObjectSPtr.h"  // for WidgetSPtr

namespace xoj::blocks {

/// A label of a text to read: it wraps, can be marked and copied, and Tab goes past it
GtkWidget* newReadingLabel(bool heading);

/**
 * A box with a widget for each part. What a part says the same as before keeps its widget untouched, so that what is
 * marked in it stays.
 */
class RichText final {
public:
    RichText();

    GtkWidget* widget() const { return box.get(); }
    void show(std::vector<xoj::markdown::Part> parts);
    /// The class is set on the text of each part
    void setTextClass(const char* css, bool on);
    /// How wide the longest line is if the text is at most `most` wide
    int longestLine(int most) const;
    /// What is read on screen, without marks
    std::string plainText() const;
    /// The text marked by the user in one part, or empty
    std::string markedText() const;

private:
    struct Shown {
        xoj::markdown::Part part;
        GtkWidget* widget;  ///< In the box
        GtkWidget* text;    ///< A GtkLabel or a GtkTextView, in it or it
    };
    Shown make(const xoj::markdown::Part& part) const;
    void fill(Shown& shown) const;
    void space();

    xoj::util::WidgetSPtr box;
    std::vector<Shown> shown;
    std::vector<std::string> classes;
};

}  // namespace xoj::blocks
