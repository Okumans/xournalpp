/*
 * Xournal++
 *
 * The container of the contextual style bar: lays out the groups that fit, the rest moves into the "⋯" menu
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <vector>      // for vector

#include <glib-object.h>  // for G_DECLARE_FINAL_TYPE
#include <gtk/gtk.h>      // for GtkWidget

G_BEGIN_DECLS

#define XOJ_TYPE_STYLE_ROW_BOX (xoj_style_row_box_get_type())
G_DECLARE_FINAL_TYPE(XojStyleRowBox, xoj_style_row_box, XOJ, STYLE_ROW_BOX, GtkWidget)

G_END_DECLS

/**
 * A horizontal row of groups in priority order, with a 1 px separator between neighbours and a "more" button at the
 * end.
 *
 * - The groups the context hides (gtk_widget_set_visible) take no space.
 * - Of the others, the first ones that fit the allocated width are shown (xoj::stylebar::fittingGroupCount); the rest
 *   are hidden with gtk_widget_set_child_visible, which does not queue a resize. The "more" button is shown only then.
 * - The minimum width is the "more" button's: the row never forces the window wider. The natural width shows every
 *   group.
 * - Every child is laid out from the start edge. A row with every group sits wherever the parent puts it (halign).
 */
GtkWidget* xoj_style_row_box_new();

/// Appends a group (after the existing ones: the order is the priority order). The row owns it.
void xoj_style_row_box_append_group(XojStyleRowBox* self, GtkWidget* group);

/// Takes a group out again, and lets go of it
void xoj_style_row_box_remove_group(XojStyleRowBox* self, GtkWidget* group);

/// The button at the end, shown when some visible group does not fit. The row owns it.
void xoj_style_row_box_set_more(XojStyleRowBox* self, GtkWidget* more);

/**
 * Called during the allocation when other groups than before are visible but do not fit. Runs inside size_allocate: the
 * callback must not resize the row.
 */
void xoj_style_row_box_set_overflow_callback(XojStyleRowBox* self, std::function<void()> callback);

/// The groups which are visible but do not fit, in the order of the row, as of the last allocation
const std::vector<GtkWidget*>& xoj_style_row_box_get_overflow(XojStyleRowBox* self);

/// True horizontal natural width of the visible groups and separators, ignoring any in-flight width animation
int xoj_style_row_box_content_natural_width(XojStyleRowBox* self);

/// Smoothly animates the row's reported natural width from `fromWidth` to `toWidth` (snaps if animations are disabled)
void xoj_style_row_box_animate_width(XojStyleRowBox* self, int fromWidth, int toWidth);

/// Stops any in-flight width animation and returns the row to its exact natural width
void xoj_style_row_box_stop_width_animation(XojStyleRowBox* self);

/// Returns true while a width animation is currently in flight
bool xoj_style_row_box_is_animating_width(XojStyleRowBox* self);
