/*
 * Xournal++
 *
 * What the select tools have in common: select what is in an area of a page, or the element under a point
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

class Selector;
class XojPageView;

namespace xoj::select {

/**
 * Selects the element a click at (x, y) picks, in page coordinates.
 * @param add to what is selected already, if anything is
 * @param allLayers look through every visible layer and make the element's the active one; not together with add
 */
bool selectAt(XojPageView& view, double x, double y, bool add, bool allLayers);

/**
 * Adds to the selection the topmost element at (x, y), in page coordinates, if it is not selected: a selected element
 * on top is not clicked through.
 * @return whether an element was added. A drag of the selection which was running is then cancelled.
 */
bool addTopmostAt(XojPageView& view, double x, double y);

/**
 * Selects what is inside the finished area, or the element under it if the area is only a tap. An area on all layers
 * takes the topmost layer with something in it, and makes it the active one.
 * @param x, y where the pointer was released, in page coordinates
 * @param add to what is selected already, if anything is
 */
void selectArea(XojPageView& view, Selector& area, double x, double y, bool add);

}  // namespace xoj::select
