/*
 * Xournal++
 *
 * Poppler GLib Implementation
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <memory>
#include <mutex>
#include <string>  // for string

#include <glib.h>     // for GError, gpointer, gsize
#include <poppler.h>  // for PopplerDocument

#include "pdf/base/XojPdfDocumentInterface.h"  // for XojPdfDocumentInterface
#include "pdf/base/XojPdfPage.h"               // for XojPdfPageSPtr

#include "filesystem.h"  // for path

class XojPdfBookmarkIterator;

class PopplerGlibDocument: public XojPdfDocumentInterface {
public:
    PopplerGlibDocument();

public:
    std::unique_ptr<XojPdfDocumentInterface> clone() const override;
    void assign(XojPdfDocumentInterface* doc) override;
    bool equals(XojPdfDocumentInterface* doc) const override;

public:
    bool save(fs::path const& filepath, GError** error) const override;
    bool load(fs::path const& filepath, std::string password, GError** error) override;
    bool load(std::unique_ptr<std::string> data, std::string password, GError** error) override;
    bool load(std::shared_ptr<const std::string> data, std::string password, GError** error) override;
    bool isLoaded() const override;
    void reset() override;

    XojPdfPageSPtr getPage(size_t page) const override;
    size_t getPageCount() const override;
    XojPdfBookmarkIterator* getContentsIter() const override;

private:
    /// Takes over a freshly loaded document. A null one leaves the current document in place: returns false.
    bool replaceBy(PopplerDocument* loaded);

    // To copy, compare or let go of these needs no mutex: nobody waits for a render there. See PopplerRelease.h
    std::shared_ptr<PopplerDocument> document;
    /// Remembered: whoever finishes a stroke may ask for it, and must not wait for a render
    size_t pageCount = 0;
    /// Of the library, for this document
    std::shared_ptr<std::mutex> mutex;
};
