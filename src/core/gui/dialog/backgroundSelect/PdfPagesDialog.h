/*
 * Xournal++
 *
 * Dialog to select a PDF page (to insert as background)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <memory>      // for unique_ptr
#include <vector>      // for vector

#include <gtk/gtk.h>

#include "gui/widgets/PageThumbnailGrid.h"  // for PageThumbnailGrid

#include "BackgroundSelectDialogBase.h"  // for BackgroundSelectDialogBase

class Document;
class GladeSearchpath;
class Settings;


class PdfPagesDialog final: public BackgroundSelectDialogBase {
public:
    PdfPagesDialog(GladeSearchpath* gladeSearchPath, Document* doc, Settings* settings,
                   std::function<void(size_t)> callback);
    ~PdfPagesDialog();

protected:
    size_t getEntryCount() const override;
    GtkWidget* getEntryWidget(size_t index) const override;
    bool isEntryVisible(size_t index) const override;

private:
    /// Hide the pages that already are the background of some page
    bool hideUsed = false;

    /// Takes parameter the pdf page number
    std::function<void(size_t)> callback;

    /// For each page of the PDF, whether it is the background of some page
    std::vector<bool> used;
    /// The thumbnails. Last, to be destroyed first: the functions above answer until then.
    std::unique_ptr<xoj::popup::PageThumbnailGrid> grid;
};
