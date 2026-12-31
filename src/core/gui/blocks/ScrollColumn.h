/*
 * Xournal++
 *
 * A column of many rows which scrolls: only the rows in sight get a place, so that 500 cost little more than 5
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <vector>      // for vector

#include <gtk/gtk.h>  // for GtkWidget

namespace xoj::blocks {

/**
 * A widget which GtkScrolledWindow scrolls by itself (GtkScrollable). Who is at the end stays at the end while rows
 * grow or come; who is not keeps the row which is first in sight where it is, whatever happens above it.
 *
 * A row which was measured keeps its height until it comes into sight. Rows which are not in sight and whose height
 * may be wrong (the width or the font has changed) are measured again by measureStale(), a few at a time.
 */
struct Row {
    GtkWidget* widget;
    int gap;  ///< Above, unless it is the first
};

GtkWidget* newScrollColumn();
/// All rows, in their order. A widget which is not among them any more is taken out
void setRows(GtkWidget* column, const std::vector<Row>& rows);
/// From now on the end stays in sight, until the user scrolls up
void goToEnd(GtkWidget* column);
/// Where rows are, for what wants to measure some again
void setStaleCallback(GtkWidget* column, std::function<void()> callback);
/// The row has changed, and may not be in sight
void rowChanged(GtkWidget* column, GtkWidget* row);
/// Measures rows with a wrong height until the time is up. @param deadline of g_get_monotonic_time()
/// @return whether some are left
bool measureStale(GtkWidget* column, gint64 deadline);
/// The width for the rows, or 0 before the first layout
int rowWidth(GtkWidget* column);
/// Measures a new row at the width of the column, so that it need not be done in a frame
void prepareRow(GtkWidget* column, GtkWidget* row);
/// The last row which is in sight as a whole, else the last one in sight, or nullptr
GtkWidget* lastRowInSight(GtkWidget* column);

}  // namespace xoj::blocks
