#include "PageTransformPreview.h"

#include <algorithm>           // for min, max
#include <cmath>               // for ceil, round
#include <condition_variable>  // for condition_variable
#include <mutex>               // for mutex, unique_lock
#include <numbers>             // for pi
#include <utility>             // for move

#include "control/PdfCache.h"                 // for PdfCache
#include "control/PdfPageDrawing.h"           // for drawWithPdf
#include "control/settings/Settings.h"        // for Settings
#include "model/Document.h"                   // for Document
#include "model/Element.h"                    // for Element
#include "model/Layer.h"                      // for Layer
#include "model/XojPage.h"                    // for XojPage
#include "util/Util.h"                        // for execInUiThread
#include "view/DocumentView.h"                // for DocumentView
#include "view/background/BackgroundFlags.h"  // for BackgroundFlags
#include "view/background/BackgroundView.h"   // for BackgroundView

using namespace xoj::popup;
using xoj::PageSize;
using xoj::PageTransform;
using xoj::util::Rectangle;

namespace {
/// Of the longer side, in pixels. Enough for a HiDPI screen.
constexpr double PICTURE_LENGTH = 900.0;
/// How strongly the parts beside the page are drawn
constexpr double CUT_OFF_ALPHA = 0.45;
constexpr double CUT_OFF_PAPER_ALPHA = 0.25;
/// How much around the page can be seen, in terms of its longer side
constexpr double SURROUNDINGS = 1.0;

Rectangle<double> wholeOf(PageSize s) { return {0, 0, s.width, s.height}; }

xoj::util::CairoSurfaceSPtr makeSurface(const Rectangle<double>& area, double scale) {
    const auto pixels = [scale](double length) { return std::max(1, static_cast<int>(std::ceil(length * scale))); };
    return xoj::util::CairoSurfaceSPtr(
            cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixels(area.width), pixels(area.height)), xoj::util::adopt);
}

double pictureScale(PageSize s) { return PICTURE_LENGTH / std::max({s.width, s.height, 1.0}); }

/// Of the PDF, for the background in PageTransformPreview::render()
std::optional<xoj::view::PdfPartRequest> neededPdf(const XojPage& page) {
    const PageSize size{page.getWidth(), page.getHeight()};
    const double scale = pictureScale(size);
    const auto surface = makeSurface(wholeOf(size), scale);
    const xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    cairo_scale(cr.get(), scale, scale);
    xoj::view::BackgroundFlags flags = xoj::view::BACKGROUND_SHOW_ALL;
    flags.forceVisible = xoj::view::FORCE_VISIBLE;
    return xoj::view::PdfPartRequest::of(page, cr.get(), flags);
}

/// Paints a surface that covers an area of the old page, with so many pixels per point, to where the transform puts it
void paint(cairo_t* cr, cairo_surface_t* surface, double pixelsPerPoint, const Rectangle<double>& area,
           const PageTransform& t, double alpha) {
    if (!surface) {
        return;
    }
    cairo_save(cr);
    cairo_translate(cr, t.shift.x, t.shift.y);
    cairo_scale(cr, t.scale, t.scale);
    cairo_rotate(cr, t.degreesCW * std::numbers::pi / 180.0);
    cairo_translate(cr, area.x, area.y);
    cairo_rectangle(cr, 0, 0, area.width, area.height);  // the surface ends with a whole pixel
    cairo_clip(cr);
    cairo_scale(cr, 1.0 / pixelsPerPoint, 1.0 / pixelsPerPoint);
    cairo_set_source_surface(cr, surface, 0, 0);
    cairo_paint_with_alpha(cr, alpha);
    cairo_restore(cr);
}

void addRectangle(cairo_t* cr, const Rectangle<double>& r) { cairo_rectangle(cr, r.x, r.y, r.width, r.height); }
}  // namespace

struct PageTransformPreview::WorkerState {
    std::mutex mutex;
    std::condition_variable wakeUp;
    std::optional<size_t> wanted;  ///< Only the page asked for last matters
    bool cancelled = false;

    std::optional<size_t> next() {
        std::unique_lock lock(mutex);
        wakeUp.wait(lock, [this] { return cancelled || wanted; });
        return cancelled ? std::nullopt : std::exchange(wanted, std::nullopt);
    }
};

PageTransformPreview::PageTransformPreview(GtkDrawingArea* area, Document* doc, Settings* settings):
        area(area), doc(doc), settings(settings), state(std::make_shared<WorkerState>()) {
    gtk_drawing_area_set_draw_func(
            area,
            +[](GtkDrawingArea*, cairo_t* cr, int width, int height, gpointer self) {
                static_cast<PageTransformPreview*>(self)->draw(cr, width, height);
            },
            this, nullptr);
}

PageTransformPreview::~PageTransformPreview() { stop(); }

void PageTransformPreview::show(size_t newPage, const xoj::PageChange& newChange) {
    this->change = newChange;
    gtk_widget_queue_draw(GTK_WIDGET(this->area));
    if (this->page == newPage || !this->doc) {
        return;
    }
    this->page = newPage;
    this->picture.reset();
    {
        std::shared_lock lock(*this->doc);
        this->pageRef = this->doc->getPage(newPage);
    }
    if (!this->worker.isRunning()) {
        startWorker();
    }
    {
        std::lock_guard lock(this->state->mutex);
        this->state->wanted = newPage;
    }
    this->state->wakeUp.notify_one();
}

auto PageTransformPreview::render(const ConstPageRef& page, DocumentView& view) -> Picture {
    using namespace xoj::view;
    Picture res;
    const PageSize size{page->getWidth(), page->getHeight()};
    const double scale = pictureScale(size);
    res.pixelsPerPoint = scale;

    const auto drawOn = [&](const Rectangle<double>& where, auto&& draw) {
        auto surface = makeSurface(where, scale);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        cairo_scale(cr.get(), scale, scale);  // the same for both, or PDF pages cannot be drawn
        cairo_translate(cr.get(), -where.x, -where.y);
        draw(cr.get());
        return surface;
    };

    if (page->getBackgroundType().isSpecial()) {
        res.background = drawOn(wholeOf(size), [&](cairo_t* cr) {
            cairo_set_source_rgb(cr, 1, 1, 1);
            cairo_paint(cr);
            BackgroundFlags flags = BACKGROUND_SHOW_ALL;
            flags.forceVisible = FORCE_VISIBLE;
            view.initDrawing(page, cr, true);
            view.drawBackground(flags);
            view.finializeDrawing();
        });
    }

    // Annotations can be beside the page, from where a larger one gets them back
    std::optional<Rectangle<double>> all;
    for (const Layer* layer: page->getLayersView()) {
        for (const Element* element: layer->getElementsView()) {
            if (all) {
                all->unite(element->getBoundingBox());
            } else {
                all = element->getBoundingBox();
            }
        }
    }
    if (all) {
        all = all->intersects({-size.width, -size.height, 3 * size.width, 3 * size.height});
    }
    if (all && all->width > 0 && all->height > 0) {
        res.annotationsArea = *all;
        res.annotations = drawOn(*all, [&](cairo_t* cr) {
            view.drawPage(page, cr, true,
                          {HIDE_PDF_BACKGROUND, HIDE_IMAGE_BACKGROUND, HIDE_RULING_BACKGROUND,
                           DONT_FORCE_BACKGROUND_COLOR, FORCE_VISIBLE});
        });
    }
    return res;
}

void PageTransformPreview::startWorker() {
    // The worker must not touch the preview: it only hands the pictures over to the UI thread
    this->worker.start([this, state = this->state, doc = this->doc,
                        settings = this->settings](xoj::util::LeavableThread::Owner& owner) {
        std::shared_ptr<PdfCache> cache;
        {
            std::shared_lock lock(*doc);
            if (doc->getPdfPageCount() > 0) {
                cache = std::make_shared<PdfCache>(doc->getPdfDocument(), settings);
            }
        }
        xoj::view::PdfPart pdf;
        DocumentView view;
        view.setPdfPart(&pdf);

        while (const auto number = state->next()) {
            Picture result;
            {
                const auto there = [&] { return *number < doc->getPageCount(); };
                bool drawn = false;
                const bool finished = xoj::drawWithPdf(
                        *doc, cache, pdf, [&] { return there() ? neededPdf(*doc->getPage(*number)) : std::nullopt; },
                        [&] {
                            if (there()) {
                                result = render(doc->getPage(*number), view);
                                drawn = true;
                            }
                        },
                        [&owner](const std::function<void()>& work) { return owner.workWithout(work); });
                if (!finished || !drawn) {
                    continue;
                }
            }
            Util::execInUiThread([this, state, number = *number, result = std::move(result)]() {
                {
                    std::lock_guard lock(state->mutex);
                    if (state->cancelled) {
                        return;  // The preview may be gone
                    }
                }
                if (this->page == number) {
                    this->picture = result;
                    gtk_widget_queue_draw(GTK_WIDGET(this->area));
                }
            });
        }
    });
}

void PageTransformPreview::stop() {
    {
        std::lock_guard lock(this->state->mutex);
        this->state->cancelled = true;
    }
    this->state->wakeUp.notify_all();
    this->worker.leave();
    this->doc = nullptr;
}

void PageTransformPreview::draw(cairo_t* cr, int width, int height) {
    if (!this->pageRef) {
        return;
    }
    const PageSize before{this->pageRef->getWidth(), this->pageRef->getHeight()};
    const PageTransform moved = this->change.forPage(before);
    const PageTransform stays{0, 1.0, {}, moved.size};
    const PageTransform& annotationsTransform = this->change.annotations ? moved : stays;
    const bool pattern = !this->pageRef->getBackgroundType().isSpecial();

    const auto paper = wholeOf(moved.size);
    // A pattern does not move: there, the outline is the one of the sheet the annotations are on
    const auto oldPaper = (pattern ? annotationsTransform : moved).apply(wholeOf(before));

    // All of the old page is in view, unless it is much larger than the new one
    const double around = SURROUNDINGS * std::max(paper.width, paper.height);
    auto shown = paper;
    shown.unite(oldPaper);
    if (auto limited = shown.intersects({-around, -around, paper.width + 2 * around, paper.height + 2 * around})) {
        shown = *limited;
    }

    constexpr double MARGIN = 6;
    const double scale = std::min((width - 2 * MARGIN) / shown.width, (height - 2 * MARGIN) / shown.height);
    if (scale <= 0) {
        return;
    }
    const double x = std::round((width - shown.width * scale) / 2 - shown.x * scale);
    const double y = std::round((height - shown.height * scale) / 2 - shown.y * scale);
    const Rectangle<double> sheet{x, y, std::max(1.0, std::round(paper.width * scale)),
                                  std::max(1.0, std::round(paper.height * scale))};

    GdkRGBA fg;
    gtk_widget_get_color(GTK_WIDGET(this->area), &fg);
    const bool resized = oldPaper.x < -0.5 || oldPaper.y < -0.5 || std::abs(oldPaper.width - paper.width) > 0.5 ||
                         std::abs(oldPaper.height - paper.height) > 0.5;

    const auto drawContent = [&](double alpha) {
        cairo_translate(cr, x, y);
        cairo_scale(cr, scale, scale);
        if (this->picture) {
            const Picture& p = *this->picture;
            paint(cr, p.background.get(), p.pixelsPerPoint, wholeOf(before), moved, alpha);
            paint(cr, p.annotations.get(), p.pixelsPerPoint, p.annotationsArea, annotationsTransform, alpha);
        }
    };

    // Beside the page
    cairo_save(cr);
    cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
    cairo_rectangle(cr, 0, 0, width, height);
    addRectangle(cr, sheet);
    cairo_clip(cr);
    // A bit of paper below, or dark ink could not be seen in a dark theme
    cairo_set_source_rgba(cr, 1, 1, 1, CUT_OFF_PAPER_ALPHA);
    cairo_rectangle(cr, x + oldPaper.x * scale, y + oldPaper.y * scale, oldPaper.width * scale,
                    oldPaper.height * scale);
    cairo_fill(cr);
    drawContent(CUT_OFF_ALPHA);
    cairo_restore(cr);

    // The page
    cairo_set_source_rgba(cr, 0, 0, 0, 0.18);
    cairo_rectangle(cr, sheet.x + 1, sheet.y + 2, sheet.width, sheet.height);
    cairo_fill(cr);
    cairo_save(cr);
    addRectangle(cr, sheet);
    cairo_clip(cr);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    if (pattern) {
        cairo_save(cr);
        cairo_translate(cr, x, y);
        cairo_scale(cr, scale, scale);
        xoj::view::BackgroundView::drawRuled(cr, paper.width, paper.height, this->pageRef->getBackgroundColor(),
                                             this->pageRef->getBackgroundType(), std::max(1.0, 0.5 / scale));
        cairo_restore(cr);
    }
    drawContent(1.0);
    cairo_restore(cr);

    cairo_set_line_width(cr, 1);
    if (resized) {
        const double dashes[] = {4, 3};
        cairo_set_dash(cr, dashes, 2, 0);
        // Over the page, the text color of a dark theme would be invisible
        for (const bool onPaper: {false, true}) {
            cairo_save(cr);
            if (!onPaper) {
                cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
                cairo_rectangle(cr, 0, 0, width, height);
                cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.4);
            } else {
                cairo_set_source_rgba(cr, 0, 0, 0, 0.3);
            }
            addRectangle(cr, sheet);
            cairo_clip(cr);
            cairo_rectangle(cr, std::round(x + oldPaper.x * scale) + 0.5, std::round(y + oldPaper.y * scale) + 0.5,
                            std::max(1.0, std::round(oldPaper.width * scale) - 1),
                            std::max(1.0, std::round(oldPaper.height * scale) - 1));
            cairo_stroke(cr);
            cairo_restore(cr);
        }
        cairo_set_dash(cr, nullptr, 0, 0);
    }
    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.45);
    cairo_rectangle(cr, sheet.x + 0.5, sheet.y + 0.5, sheet.width - 1, sheet.height - 1);
    cairo_stroke(cr);
}
