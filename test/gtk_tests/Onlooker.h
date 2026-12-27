/*
 * Xournal++
 *
 * For GTK tests: what a save or a render could see while a step is undone or redone
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "control/Control.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/DocumentListener.h"
#include "model/PageListener.h"
#include "model/XojPage.h"

namespace xoj::test {

/**
 * Looks at the document each time a listener is told of a change. The document is free then, so somebody else could
 * read it as well.
 */
class Onlooker: private DocumentListener {
public:
    /// @param content the document as a text. It locks the document itself
    Onlooker(Control& control, std::function<std::string()> content):
            doc(*control.getDocument()), content(std::move(content)) {
        this->registerListener(this->doc.getHandler());
        for (size_t i = 0; i < this->doc.getPageCount(); ++i) {
            this->pages.push_back(std::make_unique<Page>(*this, this->doc.getPage(i)));
        }
    }
    ~Onlooker() override { this->unregisterListener(); }

    /// What was seen, or "locked" where a listener was told with the document locked
    std::vector<std::string> seen;

private:
    void look() {
        if (!this->doc.try_lock_shared()) {
            this->seen.emplace_back("locked");
            return;
        }
        this->doc.unlock_shared();
        this->seen.push_back(this->content());
    }

    void documentChanged(DocumentChangeType) override { look(); }
    void pageSizeChanged(size_t) override { look(); }
    void pageChanged(size_t) override { look(); }
    void pageInserted(size_t, const PageRef&) override { look(); }
    void pageDeleted(size_t) override { look(); }
    void pageMoved(size_t, size_t) override { look(); }

    class Page: public PageListener {
    public:
        Page(Onlooker& owner, const PageRef& page): owner(owner), page(page) { this->registerToHandler(page); }
        ~Page() override { this->unregisterFromHandler(); }

        void rectChanged(xoj::util::Rectangle<double>&) override { this->owner.look(); }
        void rangeChanged(Range&) override { this->owner.look(); }
        void elementChanged(const Element*) override { this->owner.look(); }
        void elementsChanged(const std::vector<const Element*>&, const Range&) override { this->owner.look(); }
        void pageChanged() override { this->owner.look(); }
        void layerListChanged() override { this->owner.look(); }
        void layerInUseChanged() override { this->owner.look(); }
        void layersLookChanged() override { this->owner.look(); }

    private:
        Onlooker& owner;
        PageRef page;
    };

    Document& doc;
    std::function<std::string()> content;
    std::vector<std::unique_ptr<Page>> pages;
};

}  // namespace xoj::test
