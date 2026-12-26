/*
 * Xournal++
 *
 * A page (PDF or drawings or both)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>    // for atomic
#include <cstddef>   // for size_t
#include <cstdint>   // for uint64_t
#include <memory>    // for shared_ptr
#include <optional>  // for optional
#include <string>    // for string
#include <vector>    // for vector

#include "util/Color.h"  // for Color
#include "util/PointerContainerView.h"
#include "util/Util.h"  // for npos

#include "BackgroundImage.h"  // for BackgroundImage
#include "Extras.h"           // for Extras
#include "Layer.h"            // for Layer, Layer::Index
#include "LinkTarget.h"       // for PageId
#include "PageHandler.h"      // for PageHandler
#include "PageType.h"         // for PageType
#include "ShapeTypes.h"       // for ShapeId

class Element;
class Shape;

class XojPage: public PageHandler {
public:
    XojPage(double width, double height, bool suppressLayerCreation = false);
    ~XojPage() override;
    XojPage(const XojPage& page);
    void operator=(const XojPage& p) = delete;

    /// Names this page for the links that lead to it. A copy of a page is another page.
    PageId getId() const;

    /**
     * Grows each time AppEvents is told that the page was edited, so that somebody who saw the page can skip it while
     * the number is the same. Not in the file. Only AppEvents raises it: every undo step passes there, and what changes
     * a page without one notes it there too.
     */
    uint64_t getRevision() const { return revision.load(); }
    void raiseRevision() { ++revision; }

    // Do not modify layers directly, use LayerController
    // So notification can be sent on change
protected:
    void addLayer(Layer* layer);
    void insertLayer(Layer* layer, Layer::Index index);
    /// Returns the empty layer which took its place if it was the only one, else nullptr
    Layer* removeLayer(Layer* layer);
    void setLayerVisible(Layer::Index layerId, bool visible);

public:
    // Also set the size over doc->setPageSize!
    void setBackgroundPdfPageNr(size_t page);

    void setBackgroundType(const PageType& bgType);
    const PageType& getBackgroundType() const;

    /**
     * Do not call this, cal doc->setPageSize(Page * p, double width, double height);
     */
    void setSize(double width, double height);

    double getWidth() const;
    double getHeight() const;

    size_t getPdfPageNr() const;

    bool isAnnotated() const;

    void setBackgroundColor(Color color);
    Color getBackgroundColor() const;

    std::vector<Layer*>& getLayers();
    xoj::util::PointerContainerView<std::vector<Layer*>> getLayersView() const;

    Layer::Index getLayerCount() const;
    Layer::Index getSelectedLayerId();
    void setSelectedLayerId(Layer::Index id);
    bool isLayerVisible(Layer::Index layerId) const;

    Layer* getSelectedLayer();

    struct FoundShape {
        Layer* layer = nullptr;
        Shape* shape = nullptr;
    };
    /// The shape at this address with this id, and its layer; both null when it is not on the page anymore. `shape`
    /// is compared, never dereferenced: it may have been freed (the id guards against a new shape at the same
    /// address). The caller holds the document lock.
    FoundShape findShape(const Element* shape, ShapeId id) const;

    BackgroundImage& getBackgroundImage();
    const BackgroundImage& getBackgroundImage() const;
    void setBackgroundImage(BackgroundImage img);

    std::string getBackgroundName() const;
    bool backgroundHasName() const;
    void setBackgroundName(const std::string& newName);
    void resetBackgroundName();

    auto getHighlighterOperator() const -> cairo_operator_t;

    /// See xoj::Extras
    const xoj::Extras& getExtras() const { return extras; }
    void setExtras(xoj::Extras value) { extras = std::move(value); }
    const xoj::Extras& getBackgroundExtras() const { return backgroundExtras; }
    void setBackgroundExtras(xoj::Extras value) { backgroundExtras = std::move(value); }

    /**
     * Copies this page an all it's contents to a new page
     */
    XojPage* clone();

    /// A copy which is still this page: it keeps the id, so links find it. For Document::copyForOutput()
    std::shared_ptr<XojPage> copyForOutput() const;

private:
    PageId id = newPageId();

    /**
     * The Background image if any
     */
    BackgroundImage backgroundImage;

    /**
     * The size of the page
     */
    double width = 0;
    double height = 0;

    /**
     * The layer list
     */
    std::vector<Layer*> layer;

    /**
     * The current selected layer ID
     */
    Layer::Index currentLayer = npos;

    /**
     * The Background Type of the page
     */
    PageType bgType;

    /**
     * If the page has a PDF background, the page number of the PDF Page
     */
    size_t pdfBackgroundPage = npos;

    /**
     * The background color if the background type is plain
     */
    Color backgroundColor{Colors::white};

    /**
     * Background visible
     */
    bool backgroundVisible = true;

    /**
     * Background name
     */
    std::optional<std::string> backgroundName;

    xoj::Extras extras;
    xoj::Extras backgroundExtras;

    // Allow LoadHandler to add layers directly
    friend class LoadHandler;

    // Allow LayerController to modify layers of a page
    // Notifications were be sent
    friend class LayerController;

private:
    std::atomic<uint64_t> revision = 0;  ///< See getRevision()
};
