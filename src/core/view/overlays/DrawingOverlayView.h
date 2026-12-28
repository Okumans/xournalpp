/*
 * Xournal++
 *
 * The drawing of a running gesture, shown over the page
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>

#include <cairo.h>

#include "util/DispatchPool.h"

#include "OverlayView.h"

class Drawing;
class OverlayBase;

namespace xoj::view {

class DrawingOverlayView;
class Repaintable;

/**
 * The drawing a gesture shows while it runs. The gesture owns one, InputHandler::createView() returns createView(),
 * and show() replaces what is seen. UI thread only.
 */
class DrawingPreview final {
public:
    DrawingPreview();
    ~DrawingPreview();  ///< removes the views and what they painted

    /// Repaints where the old and where the new drawing is. nullptr: nothing is shown
    void show(std::shared_ptr<const Drawing> drawing);
    const Drawing* drawing() const { return current.get(); }

    /// `gesture` is what the view belongs to (OverlayView::isViewOf): the page view removes it together with that
    std::unique_ptr<OverlayView> createView(const OverlayBase& gesture, Repaintable* parent) const;

private:
    std::shared_ptr<const Drawing> current;
    std::shared_ptr<xoj::util::DispatchPool<DrawingOverlayView>> views;
};

class DrawingOverlayView final: public OverlayView, public xoj::util::Listener<DrawingOverlayView> {
public:
    DrawingOverlayView(const DrawingPreview& preview, const OverlayBase& gesture, Repaintable* parent,
                       const std::shared_ptr<xoj::util::DispatchPool<DrawingOverlayView>>& pool);
    ~DrawingOverlayView() noexcept override;

    void draw(cairo_t* cr) const override;
    bool isViewOf(const OverlayBase* overlay) const override;
    Range getOverlayBounds() const override;

    void on(const Drawing* before, const Drawing* after) const;
    void deleteOn(const Drawing* before);  ///< deletes *this

private:
    const DrawingPreview& preview;
    const OverlayBase& gesture;
};

}  // namespace xoj::view
