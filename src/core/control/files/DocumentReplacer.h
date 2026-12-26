/*
 * Xournal++
 *
 * Puts another document into the window, and shows it where it was left the last time
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <functional>
#include <memory>
#include <optional>

#include "util/raii/AliveFlag.h"  // for AliveFlag

class Document;
class DocumentCloser;
class DocumentHandler;
class MetadataEntry;
class PageTemplateSettings;
class Settings;
class ZoomControl;

class DocumentReplacer final {
public:
    struct Host {
        std::function<bool()> hasWindow;
        std::function<void(size_t page)> scrollToPage;
        std::function<void()> showPresentation;
        /// This document comes next: the old one is closed already
        std::function<void(const Document&)> replacing;
        /// The document is there: the window shows it
        std::function<void()> shown;
    };

    /// @param doc The document of the window: it stays the same object, with other contents
    /// @param handler Hears what happens to the documents made here
    DocumentReplacer(Document& doc, DocumentHandler& handler, Settings& settings, ZoomControl& zoom,
                     DocumentCloser& closer, Host host);

    /// Without a page
    std::unique_ptr<Document> createEmptyDocument() const;
    /// An untitled document. It gets a file of its own when it is first saved, wherever its contents come from
    /// @param pageTemplate Of its page, if not the one of the settings
    std::unique_ptr<Document> createNewDocument(const std::optional<PageTemplateSettings>& pageTemplate) const;

    /// Only at the start of the program there is none
    bool hasDocument() const;

    /**
     * Forcibly replaces the opened document.
     * WARNING: Be sure the active document has been saved (or discarded) before calling replaceDocument()
     */
    void replaceDocument(std::unique_ptr<Document> doc, int scrollToPage);

private:
    void fileLoaded(int scrollToPage = -1);
    /// Goes to the page and the zoom of the last time, once the document is processed
    void loadMetadata(MetadataEntry md);

    Document* doc;
    DocumentHandler* handler;
    Settings* settings;
    ZoomControl* zoom;
    DocumentCloser* closer;
    Host host;
    xoj::util::AliveFlag aliveFlag;
};
