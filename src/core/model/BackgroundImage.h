/*
 * Xournal++
 *
 * A background image of a page
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for shared_ptr

#include <gdk-pixbuf/gdk-pixbuf.h>  // for GdkPixbuf
#include <gio/gio.h>                // for GInputStream
#include <glib.h>                   // for GError

#include "util/Size.h"  // for Size

#include "filesystem.h"  // for path

namespace xoj {
struct PageTransform;
}  // namespace xoj

struct BackgroundImage {
    friend bool operator==(const BackgroundImage& lhs, const BackgroundImage& rhs) = default;

    void free();

    void loadFile(fs::path const& filepath, GError** error);
    void loadFile(GInputStream* stream, fs::path const& filepath, GError** error);

    int getCloneId() const;
    void setCloneId(int id);
    void clearSaveState();

    fs::path getFilepath() const;
    void setFilepath(fs::path filepath);

    bool isAttached() const;
    void setAttach(bool attach);

    GdkPixbuf* getPixbuf();
    const GdkPixbuf* getPixbuf() const;

    bool isEmpty() const;

    /// Returns a copy-on-write rotated copy (deltaDegreesCW must be a multiple of 90).
    /// Resets cloneId and marks the rotated image as attached so it never aliases the original page on save.
    BackgroundImage rotated(int deltaDegreesCW) const;

    /**
     * The image for the page as transformed: turned, with white margins or cut as needed. The image covers the whole
     * page before and after.
     * @return This very image if it fits the new page as it is, otherwise one like rotated() returns
     */
    BackgroundImage transformed(const xoj::PageTransform& transform, xoj::util::Size<double> page) const;

private:
    struct Content;

    std::shared_ptr<Content> img;
};
