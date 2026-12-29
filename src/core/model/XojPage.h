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

#include "Extras.h"          // for Extras
#include "Ids.h"             // for ElementId, PageId
#include "Layer.h"           // for Layer, Layer::Index
#include "PageBackground.h"  // for PageBackground, BackgroundImage, PageType
#include "PageHandler.h"     // for PageHandler

class Document;
class DocumentWrite;
class Element;

class XojPage: public PageHandler {
public:
    /// @param suppressLayerCreation it has no layer, for whoever adds them all: it needs one before it is shown
    XojPage(double width, double height, bool suppressLayerCreation = false, PageId id = newPageId());
    /// With one empty layer
    XojPage(double width, double height, PageBackground background);
    ~XojPage() override;
    XojPage(const XojPage& page);
    void operator=(const XojPage& p) = delete;

    /// Names this page, see Ids.h: for the links that lead to it, for example. A copy of a page is another page.
    PageId getId() const;

    /**
     * Grows each time AppEvents is told that the page was edited, so that somebody who saw the page can skip it while
     * the number is the same. Not in the file. Only AppEvents raises it: every undo step passes there, and what changes
     * a page without one notes it there too.
     */
    uint64_t getRevision() const { return revision.load(); }
    void raiseRevision() { ++revision; }

    /// Called by the document it is put into, and with nullptr when it is taken out
    void setDocument(const Document* doc) { this->document = doc; }
    /// Which it is in now, or nullptr
    const Document* getDocument() const { return this->document; }

    // What changes the page asks for the lock of the document it is in, see DocumentWrite. Use EditRecorder for a page
    // which is shown: it writes the undo step and tells the listeners

    void addLayer(const DocumentWrite& write, Layer* layer);
    void insertLayer(const DocumentWrite& write, Layer* layer, Layer::Index index);
    /// Returns the empty layer which took its place if it was the only one, else nullptr
    Layer* removeLayer(const DocumentWrite& write, Layer* layer);
    void setLayerVisible(const DocumentWrite& write, Layer::Index layerId, bool visible);

    const PageBackground& getBackground() const { return background; }
    void setBackground(const DocumentWrite& write, PageBackground value);

    void setBackgroundPdfPageNr(const DocumentWrite& write, size_t page);

    void setBackgroundType(const DocumentWrite& write, const PageType& bgType);
    const PageType& getBackgroundType() const;

    void setSize(const DocumentWrite& write, double width, double height);

    double getWidth() const;
    double getHeight() const;

    size_t getPdfPageNr() const;

    bool isAnnotated() const;

    void setBackgroundColor(const DocumentWrite& write, Color color);
    Color getBackgroundColor() const;

    const std::vector<Layer*>& getLayers() const;
    xoj::util::PointerContainerView<std::vector<Layer*>> getLayersView() const;

    Layer::Index getLayerCount() const;
    Layer::Index getSelectedLayerId() const;
    /// @param id at most getLayerCount(), 0 for the background. A number from outside has to be checked by the caller
    void setSelectedLayerId(const DocumentWrite& write, Layer::Index id);
    bool isLayerVisible(Layer::Index layerId) const;

    Layer* getSelectedLayer() const;

    struct FoundElement {
        Layer* layer = nullptr;
        Element* element = nullptr;
    };
    /// The element with this id and its layer, both null when it is not on the page (any more). It looks at one after
    /// the other. The caller holds the document lock.
    FoundElement findElement(ElementId id) const;

    const BackgroundImage& getBackgroundImage() const;
    void setBackgroundImage(const DocumentWrite& write, BackgroundImage img);

    std::string getBackgroundName() const;
    bool backgroundHasName() const;
    void setBackgroundName(const DocumentWrite& write, const std::string& newName);
    void resetBackgroundName(const DocumentWrite& write);

    auto getHighlighterOperator() const -> cairo_operator_t;

    /// See xoj::Extras
    const xoj::Extras& getExtras() const { return extras; }
    void setExtras(const DocumentWrite& write, xoj::Extras value);
    const xoj::Extras& getBackgroundExtras() const { return backgroundExtras; }
    void setBackgroundExtras(const DocumentWrite& write, xoj::Extras value);

    /**
     * Copies this page an all it's contents to a new page
     */
    XojPage* clone();

    /// A copy which is still this page: it, its layers and elements keep their ids, so links find it. For
    /// Document::copyForOutput()
    std::shared_ptr<XojPage> copyForOutput() const;

private:
    XojPage(const XojPage& page, Layer* (Layer::*copyLayer)() const);

    /// The change is allowed by the lock of the document which this page is in
    void check(const DocumentWrite& write) const;
    void putOn(Layer* layer, Layer::Index index);

    PageId id = newPageId();
    const Document* document = nullptr;

    PageBackground background{PageType(PageType::LINED)};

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
     * The current selected layer ID. npos is the top one
     */
    Layer::Index currentLayer = npos;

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

    std::atomic<uint64_t> revision = 0;  ///< See getRevision()
};
