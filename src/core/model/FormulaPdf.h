/*
 * Xournal++
 *
 * The rendered PDF of a LaTeX formula
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for shared_ptr
#include <mutex>   // for mutex

#include <cairo.h>    // for cairo_t
#include <glib.h>     // for GBytes, GError
#include <poppler.h>  // for PopplerDocument

#include "util/Size.h"              // for Size
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr

/**
 * Shared by the copies of a formula, which are drawn by different threads: the page by a render job, a selection or
 * the preview of the dialog by the UI thread. Poppler keeps the cairo context it draws to in the document, so only one
 * thread may use a document at a time.
 */
class FormulaPdf {
public:
    /// @return nullptr if the data is no PDF or has no page
    static std::shared_ptr<const FormulaPdf> load(GBytes* data, GError** err);

    xoj::util::Size<double> getSize() const { return size; }
    void render(cairo_t* cr, bool forPrinting = false) const;

private:
    explicit FormulaPdf(xoj::util::GObjectSPtr<PopplerDocument> document);

    xoj::util::GObjectSPtr<PopplerDocument> document;
    xoj::util::Size<double> size{0, 0};
    mutable std::mutex mutex;  ///< For every use of the document
};
