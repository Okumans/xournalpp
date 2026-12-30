/*
 * Xournal++
 * Helper function for setting up some GtkWidget
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>
#include <string>

#include <cairo.h>
#include <gtk/gtk.h>

#include "util/raii/GObjectSPtr.h"

namespace xoj::util::gtk {
/**
 * @brief if `btn` has the GtkActionable properties action-name and action-target set, and a corresponding action has
 * been added to any ascendent's GActionMap, then make the ToggleButton to never be unset when clicking on it. Only
 * changing the action state can unset the button (e.g. by clicking on another button with the same action but a
 * different state).
 */
void setToggleButtonUnreleasable(GtkToggleButton* btn);

/**
 * @brief Same as gtk_widget_insert_action_group(), but also remembers the group on the widget so that
 * setToggleButtonUnreleasable() can find actions whose prefix is neither "win" nor "app" (GTK4 offers no public way
 * to fetch a previously inserted group). Use it for every group a "unreleasable" toggle button relies on.
 */
void insertActionGroup(GtkWidget* widget, const char* prefix, GActionGroup* group);

/**
 * @brief The name a screen reader announces for the widget: for controls that show no text of their own (a colour
 * dot, a drawing, "—")
 */
void setAccessibleLabel(GtkWidget* widget, const char* label);
/// The name of a button which shows a value: a screen reader reads both
void setAccessibleNameAndValue(GtkWidget* widget, const std::string& name, const std::string& value);

/**
 * @brief A screen reader says the text now. Use it in place of gtk_accessible_announce(), which crashes with GTK 4.14
 * if the desktop has no service for screen readers
 */
void announce(GtkWidget* widget, const char* text);

/**
 * @brief Show the full text of the label in a tooltip while the label has to cut it
 */
void setTooltipWhenEllipsized(GtkLabel* label);

/**
 * @brief Make so a widget is automatically enabled/disabled whenever the given action is
 */
void setWidgetFollowActionEnabled(GtkWidget* w, GAction* a);

/**
 * @brief returns the user-space DPI (i.e. scaled by HiDPI scaling) of the monitor the widget is on.
 * Return std::nullopt if the widget is not realized, or if the monitor reports an invalid physical size
 * (e.g. RDP sessions or monitors with missing EDID data)
 */
std::optional<double> getWidgetDPI(GtkWidget* w);

/**
 * @brief To be called before the first of these dialogs opens; later calls do nothing. GtkColorDialog and GtkFontDialog
 * (and the buttons which open them) destroy their window again after they have reported that the user closed it, but
 * hold no reference: by then its memory is freed. From this call on, a closed colour or font chooser is kept until that
 * report has been made. Not other dialogs: the one for printing must not outlive its closing.
 *
 * The file chooser of GTK looks up the names of the folders in its path bar one after the other. Closed in the middle
 * of that, it removes the buttons made so far from the path bar when the lookup ends, which is after the path bar was
 * freed. The path bar of a closed file chooser is therefore kept for a while.
 */
void keepClosedChoosersUntilReported();

/**
 * @brief Convert a Cairo image surface into an immutable GdkTexture backed by copied pixel bytes.
 * Returns an empty GObjectSPtr if `surface` is null or has non-positive dimensions.
 */
xoj::util::GObjectSPtr<GdkTexture> cairoSurfaceToGdkTexture(cairo_surface_t* surface);
};  // namespace xoj::util::gtk
