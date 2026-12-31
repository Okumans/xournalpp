/*
 * Xournal++
 *
 * A job which handles preview repaint
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <optional>

#include <cairo.h>  // for cairo_surface_t, cairo_t

#include "gui/sidebar/previews/base/SidebarPreviewBaseEntry.h"  // for PreviewRenderType
#include "model/Layer.h"                                        // for Layer
#include "util/Recolor.h"
#include "util/raii/CairoWrappers.h"

#include "Job.h"  // for Job, JobType

class PdfCache;

namespace xoj::view {
class PdfPart;
}

/// What a PreviewJob takes from its entry on the UI thread: the entry's subclass may be gone while the job runs
struct PreviewRenderParams {
    int imageWidth = 1;
    int imageHeight = 1;
    int dpiScale = 1;
    double zoom = 0.15;
    std::optional<Recolor> recolor;
    unsigned request = 0;  ///< See SidebarPreviewBaseEntry::Miniature
    PreviewRenderType type = RENDER_TYPE_PAGE_PREVIEW;
    Layer::Index layer = 0;
    /// Shared: the sidebar replaces its cache while jobs still draw from the old one
    std::shared_ptr<PdfCache> pdfCache;
};

/**
 * @brief A Job which renders a SidebarPreviewPage
 */
class PreviewJob: public Job {
public:
    PreviewJob(SidebarPreviewBaseEntry* sidebar);

protected:
    void onDelete() override;
    ~PreviewJob() override;

public:
    void* getSource() override;

    void run() override;

    JobType getType() override;

private:
    void initGraphics();
    void clipToPage();
    void finishPaint();
    /// Returns false if what was to be drawn is not there any more
    bool drawPage();
    /// The same, with the document locked
    bool drawLocked(const xoj::view::PdfPart& pdf);

private:
    /**
     * Graphics buffer
     */
    xoj::util::CairoSurfaceSPtr buffer;

    /**
     * Graphics drawing
     */
    xoj::util::CairoSPtr cr;

    /**
     * Sidebar preview
     */
    SidebarPreviewBaseEntry* sidebarPreview = nullptr;

    /**
     * Immutable geometry and recolor snapshot captured on UI thread at job creation.
     */
    PreviewRenderParams params;
};
