/*
 * Xournal++
 *
 * The picture which a preview entry of the sidebar shows
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <mutex>     // for mutex
#include <optional>  // for optional

#include <gtk/gtk.h>  // for GtkWidget

#include "util/Recolor.h"
#include "util/raii/CairoWrappers.h"

/**
 * Shared by the entry which shows the picture and the job which draws it. So an entry can go away at any time without
 * waiting for its job, and what the job has drawn is there for the next entry of the same page.
 */
class SidebarPreviewPicture {
public:
    struct Miniature {
        xoj::util::CairoSurfaceSPtr surface;
        std::optional<Recolor> recolor;  ///< What the surface has been recoloured with
        int dpiScale = 1;
        unsigned version = 0;  ///< Of the content, see getVersion(). 0 for one which is only shown meanwhile
    };

    // Any thread
    Miniature get() const;
    /// Returns what was there. GTK may still hold a render node of it: it is to be released in the UI thread
    [[nodiscard]] Miniature exchange(Miniature next);

    // UI thread only
    /// Something to be shown until the first miniature is there. Ignored if that has come meanwhile
    void setPlaceholder(Miniature placeholder);
    void removePlaceholder();

    /// Of the content which is to be shown now
    unsigned getVersion() const { return this->version; }
    void contentChanged() { ++this->version; }
    bool isUpToDate(const Miniature& miniature) const {
        return miniature.surface && miniature.version == this->version;
    }

    /// The widget which shows the picture, nullptr if there is none any more
    void setWidget(GtkWidget* widget) { this->widget = widget; }
    void queueDraw() const;

private:
    mutable std::mutex mutex;  ///< Protects the miniature
    Miniature miniature;

    unsigned version = 1;
    GtkWidget* widget = nullptr;
};
