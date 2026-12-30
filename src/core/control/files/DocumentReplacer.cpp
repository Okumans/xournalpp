#include "DocumentReplacer.h"

#include <utility>  // for move

#include "control/CrashHandler.h"                   // for setEmergencyDocument
#include "control/RecentManager.h"                  // for RecentManager
#include "control/settings/MetadataManager.h"       // for MetadataManager, MetadataEntry
#include "control/settings/PageTemplateSettings.h"  // for PageTemplateSettings
#include "control/settings/Settings.h"              // for Settings
#include "control/zoom/ZoomControl.h"               // for ZoomControl
#include "model/Document.h"                         // for Document
#include "model/DocumentWrite.h"                    // for DocumentWrite
#include "model/XojPage.h"                          // for XojPage
#include "util/Util.h"                              // for execInUiThread
#include "util/safe_casts.h"                        // for as_unsigned

#include "DocumentCloser.h"  // for DocumentCloser
#include "filesystem.h"      // for path

DocumentReplacer::DocumentReplacer(Document& doc, DocumentHandler& handler, Settings& settings, ZoomControl& zoom,
                                   DocumentCloser& closer, Host host):
        doc(&doc), handler(&handler), settings(&settings), zoom(&zoom), closer(&closer), host(std::move(host)) {}

auto DocumentReplacer::createEmptyDocument() const -> std::unique_ptr<Document> {
    return std::make_unique<Document>(this->handler);
}

auto DocumentReplacer::createNewDocument(const std::optional<PageTemplateSettings>& pageTemplate) const
        -> std::unique_ptr<Document> {
    auto newDoc = createEmptyDocument();

    const auto& model = pageTemplate.value_or(this->settings->getPageTemplateSettings());

    PageBackground background{model.getBackgroundType()};
    background.color = model.getBackgroundColor();
    newDoc->addPage(DocumentWrite::unshared(*newDoc),
                    std::make_shared<XojPage>(model.getPageWidth(), model.getPageHeight(), background));
    return newDoc;
}

auto DocumentReplacer::hasDocument() const -> bool {
    this->doc->lock_shared();
    const bool noDocument = this->doc->getPageCount() == 0;
    this->doc->unlock_shared();
    return !noDocument;
}

void DocumentReplacer::replaceDocument(std::unique_ptr<Document> doc, int scrollToPage) {
    this->closer->closeDocument();

    fs::path filepath = doc->getFilepath();

    host.replacing(*doc);

    *this->doc = *doc;  // This calls fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE). No need to fire it again

    setEmergencyDocument(this->doc);

    // Set folder as last save path, so the next save will be at the current document location
    // This is important because of the new .xopp format, where Xournal .xoj handled as import,
    // not as file to load
    if (!filepath.empty()) {
        settings->setLastSavePath(filepath.parent_path());
    }

    fileLoaded(scrollToPage);
}

void DocumentReplacer::fileLoaded(int scrollToPage) {
    this->doc->lock_shared();
    auto filepath = this->doc->getEvMetadataFilename();
    this->doc->unlock_shared();

    bool goesToAPage = false;
    if (!filepath.empty()) {
        auto md = MetadataManager::getForFile(filepath);
        if (md) {
            if (scrollToPage >= 0) {
                md->page = scrollToPage;
            }
            loadMetadata(*md);
            goesToAPage = true;
        } else if (scrollToPage >= 0) {
            // Nothing is remembered about this file, but a page was asked for. Later, when the pages are laid out.
            goesToAPage = true;
            Util::execInUiThread([this, alive = aliveFlag.token(), page = as_unsigned(scrollToPage)]() {
                if (alive && host.hasWindow()) {
                    host.scrollToPage(page);
                }
            });
        }
        RecentManager::addRecentFileFilename(filepath);

        if (settings->getForceZoomToFitOnLoad()) {
            zoom->updateZoomFitValue();
            zoom->setZoomFitMode(true);
        }

    } else {
        zoom->updateZoomFitValue();
        zoom->setZoomFitMode(true);
    }

    if (!goesToAPage && host.hasWindow()) {
        // The pages were laid out with the zoom of the last document. Fitting the width to them keeps the middle of the
        // view, which can be on a later page then
        if (zoom->isZoomFitMode()) {
            zoom->updateZoomFitValue();
        }
        host.scrollToPage(0);
    }

    host.shown();
}

void DocumentReplacer::loadMetadata(MetadataEntry md) {
    // Later, when the document is processed. The application or its window may be closed by then.
    aliveFlag.post([this, md = std::move(md)]() {
        if (!host.hasWindow()) {
            return;
        }
        if (zoom->isZoomPresentationMode()) {
            host.showPresentation();
        } else if (zoom->isZoomFitMode()) {
            zoom->updateZoomFitValue();
            zoom->setZoomFitMode(true);
        } else {
            zoom->setZoomFitMode(false);
            zoom->setZoom(md.zoom * zoom->getZoom100Value());
        }
        host.scrollToPage(as_unsigned(md.page));
    });
}
