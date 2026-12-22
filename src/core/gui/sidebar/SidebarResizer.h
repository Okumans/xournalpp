/*
 * Xournal++
 *
 * The width of the sidebar and the handle on its inner edge
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional

#include <adwaita.h>  // for AdwOverlaySplitView
#include <gtk/gtk.h>  // for GtkWidget, GtkGestureDrag

#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr, WidgetSPtr

class Settings;

/**
 * Sets the side and the width of the sidebar and lets the user change the width with the handle: by dragging it, with
 * the arrow keys, Home and End, and with a double click for the default width.
 *
 * The settings hold the width the user asked for. The split view shows less of it where the window is too small, so
 * the width comes back with the space.
 */
class SidebarResizer final {
public:
    SidebarResizer(AdwOverlaySplitView* splitView, GtkWidget* handle, Settings* settings);
    ~SidebarResizer();
    SidebarResizer(const SidebarResizer&) = delete;
    SidebarResizer& operator=(const SidebarResizer&) = delete;
    SidebarResizer(SidebarResizer&&) = delete;
    SidebarResizer& operator=(SidebarResizer&&) = delete;

    /// Shows the sidebar on the side and with the width of the settings
    void applySettings();

    /// Tabs, close button and bottom bar fit in this width
    static constexpr int MIN_WIDTH = 180;
    /// While the sidebar lies over the canvas (narrow window), a part of the canvas stays free next to it
    static constexpr int MAX_OVERLAY_WIDTH = 280;

private:
    int getShownWidth() const;
    int getMaxWidth() const;
    /// The width as far as it is possible now
    int clamp(int width) const;
    void show(int width);
    /// What the user chose
    void store(int width);

    bool isOnLeftSide() const;
    /// Distance of the pointer from the outer edge of the sidebar
    double getPointerDistance(GtkGestureDrag* gesture) const;
    void updateAccessibleValue(int width);
    bool keyPressed(guint keyval, GdkModifierType state);

    void addController(GtkEventController* controller);

    xoj::util::GObjectSPtr<AdwOverlaySplitView> splitView;
    xoj::util::WidgetSPtr handle;
    Settings* settings;
    gulong collapsedSignalId = 0;

    /// Where the pointer holds the handle, relative to the edge of the sidebar
    double grabOffset = 0;
    /// The width chosen by the drag under way, if it changed it
    std::optional<int> draggedWidth;
};
