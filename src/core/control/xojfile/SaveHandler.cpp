#include "SaveHandler.h"

#include <algorithm>  // for sort, unique, lower_bound
#include <cerrno>     // for errno
#include <fstream>    // for ifstream, ofstream
#include <iterator>   // for istreambuf_iterator
#include <numeric>    // for iota
#include <string>     // for string
#include <system_error>  // for error_code
#include <utility>    // for pair
#include <vector>     // for vector

#include <cairo.h>                  // for cairo_surface_t
#include <gdk-pixbuf/gdk-pixbuf.h>  // for gdk_pixbuf_save
#include <glib.h>                   // for g_free, g_strdup_printf
#include <zip.h>                    // for zip_open, zip_file_add, ...

#include "control/exportformat/BackgroundPdf.h"  // for refusalToWrite
#include "control/xml/XmlImageNode.h"          // for XmlImageNode
#include "control/xml/XmlNode.h"               // for XmlNode
#include "control/xml/XmlPointNode.h"          // for XmlPointNode
#include "control/xml/XmlTextNode.h"           // for XmlTextNode
#include "control/xojfile/XmlAttrs.h"          // for xml_attrs
#include "control/xojfile/XmlTags.h"           // for xml_tags
#include "control/xojfile/XmlValues.h"         // for xml_values
#include "model/AudioAttachment.h"             // for AudioAttachment
#include "model/AudioContent.h"                // for AudioContent
#include "model/BackgroundImage.h"             // for BackgroundImage
#include "model/Document.h"                    // for Document
#include "model/Element.h"                     // for Element, ELEMENT_IMAGE
#include "model/Layer.h"                       // for Layer
#include "model/PageType.h"                    // for PageType
#include "model/PluginData.h"                  // for hasPluginData
#include "model/Shape.h"
#include "model/ShapeBinding.h"       // for bindTargetGeometry
#include "model/XojPage.h"            // for XojPage
#include "model/kinds/ElementKind.h"  // for kindOf
#include "pdf/base/PdfDocumentEditor.h"  // for PdfDocumentEditor
#include "pdf/base/XojPdfDocument.h"     // for XojPdfDocument
#include "util/OutputStream.h"        // for GzOutputStream, Output...
#include "util/PathUtil.h"            // for clearExtensions, normalizeAssetPath
#include "util/PlaceholderString.h"   // for PlaceholderString
#include "util/StringUtils.h"         // for StringUtils
#include "util/i18n.h"                // for FS, _F
#include "util/safe_casts.h"          // for as_unsigned

#include "config.h"  // for FILE_FORMAT_VERSION
#include "filesystem.h"


/// Name of the PDF inside a .xopp
static constexpr auto PDF_ZIP_ENTRY = "attachments/bg.pdf";
/// What the name of a PDF next to a file adds to the name of the file
static constexpr auto PDF_SIDECAR_SUFFIX = "bg.pdf";

static constexpr auto& TAG_NAMES = xoj::xml_tags::NAMES;
using TagType = xoj::xml_tags::Type;

SaveHandler::SaveHandler() {
    this->firstPdfPageVisited = false;
    this->attachBgId = 1;
}

void SaveHandler::prepareSave(const Document* doc, const fs::path& target) {
    backgroundImages.clear();
    this->sidecars.clear();
    this->createdSidecars.clear();
    this->linkedImages.clear();
    this->pdfBackgroundNode = nullptr;

    this->target = target;
    this->firstPdfPageVisited = false;
    this->attachBgId = 1;
    this->errorMessage.clear();
    this->refusal = xoj::exporting::refusalToWrite(*doc, target);
    this->errorMessage = this->refusal;
    this->pdfStorage = PdfStorage::NONE;
    this->zipContainer = false;
    this->hasPluginData = false;
    this->warningMessage.clear();
    this->extrasBytes = 0;
    this->audioEntries.clear();
    this->audioEntryNames.clear();
    this->content = fileTarget();
    this->savedDocument = doc;
    this->unwritable.clear();
    this->previewPngBytes.clear();
    this->pdfBytes.reset();
    this->cachedPrunedPdf.reset();
    this->newlyPrunedPdf.reset();
    this->pdfRevision = 0;
    this->pdfPassword.clear();
    this->referencedPdfPages.clear();
    this->previousImageSidecars = doc->getImageSidecars();

    // Collect the PDF pages in use. The live page numbers stay as they are: undo may bring back a deleted page.
    const size_t pdfPageCount = doc->getPdfPageCount();
    bool hasPdfBackgrounds = false;
    for (size_t i = 0; i < doc->getPageCount(); i++) {
        ConstPageRef p = doc->getPage(i);
        if (p->getBackgroundType().isPdfPage()) {
            hasPdfBackgrounds = true;
            if (p->getPdfPageNr() < pdfPageCount) {
                this->referencedPdfPages.push_back(p->getPdfPageNr());
            }
        }
    }
    std::sort(this->referencedPdfPages.begin(), this->referencedPdfPages.end());
    this->referencedPdfPages.erase(std::unique(this->referencedPdfPages.begin(), this->referencedPdfPages.end()),
                                   this->referencedPdfPages.end());

    if (hasPdfBackgrounds) {
        this->pdfStorage = PdfStorage::LINK;
        std::error_code ec;
        const auto linkName =
                Util::normalizeAssetPath(doc->getPdfFilepath(), target.parent_path(), doc->getPathStorageMode());
        const bool linkIsEnough = !allowZipContainer() && !doc->isAttachPdf() &&
                                  fs::is_regular_file(doc->getPdfFilepath(), ec) &&
                                  StringUtils::isXmlSafe(std::string(linkName.begin(), linkName.end()));
        if (auto bytes = doc->getPdfBytes(); bytes && !bytes->empty() && !linkIsEnough) {
            this->pdfStorage = allowZipContainer() ? PdfStorage::ZIP_ENTRY : PdfStorage::SIDECAR;
            this->pdfBytes = std::move(bytes);
            this->pdfRevision = doc->getPdfRevision();
            this->pdfPassword = doc->getPassword();
            // With no page number in range there is nothing to prune to: the PDF is kept whole rather than lost
            if (this->referencedPdfPages.empty() || !xoj::pdf::PdfDocumentEditor::canPrune()) {
                this->referencedPdfPages.resize(pdfPageCount);
                std::iota(this->referencedPdfPages.begin(), this->referencedPdfPages.end(), size_t{0});
            }
            this->cachedPrunedPdf = doc->getCachedPrunedPdf(this->pdfRevision, this->referencedPdfPages);
        }
    }

    this->zipContainer = this->pdfStorage == PdfStorage::ZIP_ENTRY;

    root.reset(new XmlNode(TAG_NAMES[TagType::XOURNAL]));

    writeHeader();
    writeExtras(*root, doc->getExtras());

    // Before the pages: the elements refer to the entries by name, and the container decides how all else is stored
    if (allowZipContainer()) {
        packAudioAttachments(doc);
    }

    this->previewNode = nullptr;
    this->previewPosition = this->root->getChildren().size();
    setPreview(doc->getPreview().get());

    for (size_t i = 0; i < doc->getPageCount(); i++) {
        PageRef p = doc->getPage(i);
        visitPage(root.get(), p, doc, static_cast<int>(i), target);
    }
    if (this->hasPluginData) {
        this->root->setAttrib(xoj::xml_attrs::FILEVERSION_STR, fileFormatVersion());
    }
    if (this->extrasBytes > xoj::Extras::MAX_BYTES_PER_DOCUMENT) {
        this->warningMessage = _("The file is saved, but it holds more data unknown to this version than can be read "
                                 "again. The next time it is opened, some of that data will be left out.");
    }
    this->savedDocument = nullptr;
}

void SaveHandler::setPreview(cairo_surface_t* preview) {
    this->previewPngBytes.clear();
    if (this->previewNode && (!preview || this->zipContainer)) {
        this->root->removeChild(this->previewNode);
        this->previewNode = nullptr;
    }
    if (!preview) {
        return;
    }
    if (this->zipContainer) {
        cairo_surface_write_to_png_stream(
                preview,
                [](void* closure, const unsigned char* data, unsigned int length) -> cairo_status_t {
                    static_cast<std::string*>(closure)->append(reinterpret_cast<const char*>(data), length);
                    return CAIRO_STATUS_SUCCESS;
                },
                &this->previewPngBytes);
        return;
    }
    if (!this->previewNode) {
        this->previewNode = new XmlImageNode(TAG_NAMES[TagType::PREVIEW]);
        this->root->insertChild(this->previewPosition, this->previewNode);
    }
    this->previewNode->setImage(preview);
}

int SaveHandler::fileFormatVersion() const {
    static_assert(FILE_FORMAT_VERSION < FILE_FORMAT_VERSION_WITH_PLUGIN_DATA, "a new format needs two new numbers");
    return this->hasPluginData ? FILE_FORMAT_VERSION_WITH_PLUGIN_DATA : FILE_FORMAT_VERSION;
}

bool SaveHandler::allowZipContainer() const { return true; }

void SaveHandler::writeHeader() {
    this->root->setAttrib(xoj::xml_attrs::CREATOR_STR, PROJECT_STRING);
    this->root->setAttrib(xoj::xml_attrs::FILEVERSION_STR, fileFormatVersion());
    this->root->addChild(new XmlTextNode(TAG_NAMES[TagType::TITLE],
                                         std::string{"Xournal++ document - see "} + PROJECT_HOMEPAGE_URL));
}

void SaveHandler::writeAudio(XmlNode& node, const AudioContent& audio) {
    if (this->content.audio && !audio.getAudioFilename().empty()) {
        /** set stroke timestamp value to the XmlPointNode */
        node.setAttrib(xoj::xml_attrs::TIMESTAMP_STR, audio.getTimestamp());
        auto audioFilename = audio.getAudioFilename().generic_u8string();
        if (const auto& attachment = audio.getAudioAttachment()) {
            if (const auto it = this->audioEntryNames.find(attachment.get()); it != this->audioEntryNames.end()) {
                audioFilename = it->second;
            } else {
                // A format without a container can only name a file: the temporary copy
                audioFilename = attachment->getFile().generic_u8string();
            }
        }
        node.setAttrib(xoj::xml_attrs::AUDIO_FILENAME_STR, audioFilename);
    }
}

void SaveHandler::packAudioAttachments(const Document* doc) {
    auto entryNamed = [this](const std::u8string& name) {
        return std::find_if(this->audioEntries.begin(), this->audioEntries.end(),
                            [&](const AudioEntry& e) { return e.name == name; });
    };
    auto pack = [&](const std::shared_ptr<const AudioAttachment>& recording) {
        if (this->audioEntryNames.contains(recording.get())) {
            return;
        }
        // Always in "attachments/": a recording in the audio folder is never named like that, so loading cannot
        // mistake one for the other. "bg..." is left to the backgrounds.
        const fs::path file = recording->getName().filename();
        std::u8string stem = file.stem().u8string();
        if (stem.starts_with(u8"bg")) {
            stem = u8"audio_" + stem;
        }
        for (int version = 1;; ++version) {
            std::u8string name = u8"attachments/" + stem;
            if (version > 1) {
                const std::string number = "_" + std::to_string(version);
                name.append(number.begin(), number.end());
            }
            name += file.extension().u8string();

            const auto taken = entryNamed(name);
            if (taken == this->audioEntries.end()) {
                this->audioEntries.push_back({name, recording});
            } else if (taken->recording->getData() != recording->getData()) {
                continue;  // Another recording of the same name
            }
            this->audioEntryNames.emplace(recording.get(), std::move(name));
            return;
        }
    };

    for (size_t i = 0; i < doc->getPageCount(); i++) {
        ConstPageRef p = doc->getPage(i);
        for (const Layer* l: p->getLayersView()) {
            std::vector<ElementPtr> copies;
            for (const Element* e: doc->getElementsToSave(l, copies)) {
                const auto* audio = dynamic_cast<const AudioContent*>(e);
                if (audio && audio->getAudioAttachment()) {
                    pack(audio->getAudioAttachment());
                }
            }
        }
    }

    for (const auto& entry: this->audioEntries) {
        auto* node = new XmlNode(TAG_NAMES[TagType::AUDIO]);
        node->setAttrib(xoj::xml_attrs::AUDIO_FILENAME_STR, entry.name);
        this->root->addChild(node);
    }
    this->zipContainer = this->zipContainer || !this->audioEntries.empty();
}

void SaveHandler::visitLayer(XmlNode* page, const Layer* l, const Document* doc) {
    auto* layer = new XmlNode(TAG_NAMES[TagType::LAYER]);
    page->addChild(layer);
    if (l->hasName()) {
        layer->setAttrib(xoj::xml_attrs::NAME_STR, l->getName().c_str());
    }
    writeExtras(*layer, l->getExtras());

    this->layerShapeTargets.clear();
    this->referencedTargets.clear();
    // With what a selection or a gesture holds: it is written like the rest, the tree keeps nothing of the copies
    std::vector<ElementPtr> copies;
    const std::vector<const Element*> elements = doc->getElementsToSave(l, copies);
    for (const Element* e: elements) {
        if (e->getType() == ELEMENT_SHAPE) {
            const auto* s = static_cast<const Shape*>(e);
            if (!s->isClosed()) {
                for (const ShapeEnd end: {ShapeEnd::Start, ShapeEnd::End}) {
                    if (const ShapeId target = s->getBinding(end).target; target != 0) {
                        this->referencedTargets.insert(target);
                    }
                }
            }
        }
        if (const auto geom = xoj::shape::bindTargetGeometry(*e)) {
            this->layerShapeTargets.insert(geom->id);
        }
    }

    for (const Element* e: elements) {
        const size_t first = layer->getChildren().size();
        visitElement(*layer, *e);

        const auto* format = xoj::xojfile::findFormat(xoj::kinds::kindOf(*e));
        const bool always = format && format->alwaysWritesAddress();
        const auto address = always || (e->getLink() && this->content.elementLinks) ?
                                     toLinkAddress(e->getLink(), *doc) :
                                     std::string();
        if (always || !address.empty()) {
            // An element can be written as several tags (a shape in a format without shapes)
            for (size_t i = first; i < layer->getChildren().size(); ++i) {
                layer->getChildren()[i]->setAttrib(xoj::xml_attrs::URL_STR, address);
            }
        }
    }
}

xoj::xojfile::FileTarget SaveHandler::fileTarget() const { return {}; }

const PageNumbers& SaveHandler::pages() const { return *this->savedDocument; }

void SaveHandler::writeExtras(XmlNode& node, const xoj::Extras& extras) {
    if (this->content.extras) {
        node.addExtras(extras);
        for (const auto& [name, value]: extras.get()) {
            this->extrasBytes += name.size() + value.size();
        }
        this->hasPluginData = this->hasPluginData || xoj::hasPluginData(extras);
    }
}

void SaveHandler::savePart(XmlNode& layer, const Element& part) {
    const auto& kind = xoj::kinds::kindOf(part);
    if (const auto* format = xoj::xojfile::findFormat(kind)) {
        format->save(layer, part, *this);
    } else if (this->unwritable.emplace(kind.id()).second) {
        appendError(FS(_F("Could not save the elements of the kind \"{1}\": this version does not know how to write "
                          "them.") %
                       std::string(kind.id())));
    }
}

void SaveHandler::visitElement(XmlNode& layer, const Element& e) {
    const size_t first = layer.getChildren().size();
    savePart(layer, e);
    // An element can be written as several tags (a shape in a format without shapes): each gets them
    for (size_t i = first; i < layer.getChildren().size(); ++i) {
        writeExtras(*layer.getChildren()[i], e.getExtras());
    }
}

void SaveHandler::visitPage(XmlNode* root, ConstPageRef p, const Document* doc, int id, const fs::path& target) {
    this->currentPageNumber = static_cast<size_t>(id) + 1;
    auto* page = new XmlNode(TAG_NAMES[TagType::PAGE]);
    root->addChild(page);
    page->setAttrib(xoj::xml_attrs::WIDTH_STR, p->getWidth());
    page->setAttrib(xoj::xml_attrs::HEIGHT_STR, p->getHeight());
    writeExtras(*page, p->getExtras());

    auto* background = new XmlNode(TAG_NAMES[TagType::BACKGROUND]);
    page->addChild(background);

    writeBackgroundName(background, p);

    using xoj::xml_attrs::BackgroundType;
    using xoj::xml_attrs::Domain;

    if (p->getBackgroundType().isPdfPage()) {
        /**
         * ATTENTION! The original xournal can only read the XML if the attributes are in the right order!
         * DO NOT CHANGE THE ORDER OF THE ATTRIBUTES!
         */

        background->setAttrib(xoj::xml_attrs::TYPE_STR, BackgroundType::NAMES[BackgroundType::PDF]);
        if (!firstPdfPageVisited) {
            firstPdfPageVisited = true;

            // A PDF without a path can only be one which was part of the document. If it is missing, it stays an
            // attached one, so that the next load reports it again.
            if (this->pdfStorage != PdfStorage::LINK || doc->getPdfFilepath().empty()) {
                background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::ATTACH]);
                background->setAttrib(xoj::xml_attrs::FILENAME_STR,
                                      this->pdfStorage == PdfStorage::ZIP_ENTRY ? PDF_ZIP_ENTRY : PDF_SIDECAR_SUFFIX);
                this->pdfBackgroundNode = background;
            } else {
                // "absolute" just means path. For backward compatibility, it is hard to change the word
                background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::ABSOLUTE]);
                auto normalizedPath = Util::normalizeAssetPath(doc->getPdfFilepath(), target.parent_path(),
                                                               doc->getPathStorageMode());
                // Only a missing PDF can still have a name XML cannot hold: any other is embedded then
                background->setAttrib(
                        xoj::xml_attrs::FILENAME_STR,
                        StringUtils::toXmlSafe(std::string(normalizedPath.begin(), normalizedPath.end())));
            }
        }
        size_t writtenPageNr = p->getPdfPageNr();
        if (this->pdfStorage != PdfStorage::LINK) {
            // A page number that was out of range stays out of range
            const auto it =
                    std::lower_bound(this->referencedPdfPages.begin(), this->referencedPdfPages.end(), writtenPageNr);
            const bool found = it != this->referencedPdfPages.end() && *it == writtenPageNr;
            writtenPageNr = found ? as_unsigned(std::distance(this->referencedPdfPages.begin(), it)) :
                                    std::max(writtenPageNr, this->referencedPdfPages.size());
        }
        background->setAttrib(xoj::xml_attrs::PAGE_NUMBER_STR, writtenPageNr + 1);
    } else if (p->getBackgroundType().isImagePage()) {
        visitImageBackground(background, p, doc, target);
    } else {
        writeSolidBackground(background, p);
    }
    writeExtras(*background, p->getBackgroundExtras());

    // no layer, but we need to write one layer, else the old Xournal cannot read the file
    if (p->getLayerCount() == 0) {
        auto* layer = new XmlNode(TAG_NAMES[TagType::LAYER]);
        page->addChild(layer);
    }

    for (const Layer* l: p->getLayersView()) {
        visitLayer(page, l, doc);
    }
}

void SaveHandler::writeSolidBackground(XmlNode* background, ConstPageRef p) {
    using xoj::xml_attrs::BackgroundType;
    background->setAttrib(xoj::xml_attrs::TYPE_STR, BackgroundType::NAMES[BackgroundType::SOLID]);
    background->setAttrib(xoj::xml_attrs::COLOR_STR, xoj::xojfile::colorString(p->getBackgroundColor()));
    const PageType& type = p->getBackgroundType();
    background->setAttrib(xoj::xml_attrs::STYLE_STR, type.id);

    // Not compatible with Xournal, so the background needs
    // to be changed to a basic one!
    if (!p->getBackgroundType().config.empty()) {
        background->setAttrib(xoj::xml_attrs::CONFIG_STR, p->getBackgroundType().config);
    }
}

void SaveHandler::writeBackgroundName(XmlNode* background, ConstPageRef p) {
    if (p->backgroundHasName()) {
        background->setAttrib(xoj::xml_attrs::NAME_STR, p->getBackgroundName());
    }
}

void SaveHandler::visitImageBackground(XmlNode* background, ConstPageRef p, const Document* doc,
                                       const fs::path& target) {
    using xoj::xml_attrs::BackgroundType;
    using xoj::xml_attrs::Domain;

    background->setAttrib(xoj::xml_attrs::TYPE_STR, BackgroundType::NAMES[BackgroundType::PIXMAP]);

    const BackgroundImage& image = p->getBackgroundImage();
    bool attach = image.isAttached() && image.getPixbuf();
    std::string linkName;
    if (!attach) {
        const auto path =
                Util::normalizeAssetPath(image.getFilepath(), target.parent_path(), doc->getPathStorageMode());
        linkName.assign(path.begin(), path.end());
        this->linkedImages.emplace_back(image.getFilepath());
        // A file naming it could not be read: the image goes into the file instead
        attach = image.getPixbuf() && !StringUtils::isXmlSafe(linkName);
    }

    if (!attach) {
        // "absolute" just means path. For backward compatibility, it is hard to change the word
        background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::ABSOLUTE]);
        // Without an image to attach, an inexact name is all that can be kept
        background->setAttrib(xoj::xml_attrs::FILENAME_STR, StringUtils::toXmlSafe(linkName));
        return;
    }

    // Pages which share an image name the same attachment
    auto info = std::find_if(this->backgroundImages.begin(), this->backgroundImages.end(),
                             [&](const ImageInfo& i) { return i.image == image; });
    if (info == this->backgroundImages.end()) {
        const std::string name =
                (this->zipContainer ? "attachments/bg_" : "bg_") + std::to_string(this->attachBgId++) + ".png";
        info = this->backgroundImages.insert(info, ImageInfo{image, fs::path(name), {}});
    }
    info->nodes.push_back(background);
    background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::ATTACH]);
    background->setAttrib(xoj::xml_attrs::FILENAME_STR, info->name.generic_string());
}

namespace {
class StringOutputStream final: public OutputStream {
public:
    using OutputStream::write;
    std::string data;
    void write(const char* buf, size_t len) override { this->data.append(buf, len); }
    void close() override {}
};
}  // namespace

void SaveHandler::refuse(const std::string& why) {
    this->refusal = why;
    this->errorMessage = why;
}

void SaveHandler::appendError(const std::string& msg) {
    if (!this->errorMessage.empty()) {
        this->errorMessage += "\n";
    }
    this->errorMessage += msg;
}

namespace {
/// Whether the file has exactly this content
bool holds(const fs::path& file, const std::string& data) {
    std::error_code ec;
    if (fs::file_size(file, ec) != data.size() || ec) {
        return false;
    }
    std::ifstream in(file, std::ios::binary);
    return std::equal(data.begin(), data.end(), std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
}  // namespace

auto SaveHandler::getPrunedPdf() -> std::shared_ptr<const std::string> {
    if (this->cachedPrunedPdf) {
        return this->cachedPrunedPdf;
    }
    std::string pruneError;
    auto pruned = xoj::pdf::PdfDocumentEditor::pruneToPages(this->pdfBytes, this->referencedPdfPages, this->pdfPassword,
                                                            &pruneError);
    if (!pruned || pruned->empty()) {
        appendError(pruneError.empty() ? _("Could not prepare the embedded PDF for saving.") : pruneError);
        return nullptr;
    }
    this->newlyPrunedPdf = pruned;
    return pruned;
}

void SaveHandler::saveTo(const fs::path& filepath, ProgressListener* listener) {
    if (!this->refusal.empty()) {
        return;  // Nothing is opened: opening alone would truncate the file
    }
    if (this->zipContainer) {
        saveToZip(filepath, listener);
        return;
    }

    GzOutputStream out(filepath);

    if (!out.getLastError().empty()) {
        this->errorMessage = out.getLastError();
        return;
    }

    saveTo(&out, listener);

    out.close();

    if (this->errorMessage.empty()) {
        this->errorMessage = out.getLastError();
    }

    if (!this->errorMessage.empty()) {
        discardSidecars();
    } else if (filepath == this->target) {
        removeSupersededSidecars();
    }
}

auto SaveHandler::saveAndReplace(const fs::path& temp, const fs::path& backup, ProgressListener* listener,
                                 const std::function<bool(const fs::path&, const fs::path&)>& rename, bool retainBackup,
                                 const std::function<std::string()>& beforeReplace) -> std::string {
    saveTo(temp, listener);
    if (!this->errorMessage.empty()) {
        std::error_code ec;
        fs::remove(temp, ec);
        return this->errorMessage;
    }
    if (beforeReplace) {
        if (auto abortReason = beforeReplace(); !abortReason.empty()) {
            std::error_code ec;
            fs::remove(temp, ec);
            discardSidecars();
            return abortReason;
        }
    }
    if (auto error = Util::replaceFile(temp, this->target, backup, rename, retainBackup); !error.empty()) {
        discardSidecars();
        return error;
    }
    if (retainBackup) {
        // Keep older sidecars alongside the retained backup of the previous notebook
        this->createdSidecars.clear();
    } else {
        removeSupersededSidecars();
    }
    return {};
}

void SaveHandler::saveToZip(const fs::path& filepath, ProgressListener* listener) {
    std::shared_ptr<const std::string> pdfToWrite;
    if (this->pdfStorage == PdfStorage::ZIP_ENTRY) {
        pdfToWrite = getPrunedPdf();
        if (!pdfToWrite) {
            return;
        }
    }

    StringOutputStream xmlOut;
    xmlOut.write("<?xml version=\"1.0\" standalone=\"no\"?>\n");
    root->writeOut(&xmlOut, listener);

    const std::string mimetype = "application/xournal++";
    const std::string version = std::to_string(fileFormatVersion());
    const std::string versionInfo = "current=" + version + "\nmin=" + version + "\n";

    // libzip reads the buffers in zip_close(): they must outlive it
    std::vector<std::pair<std::string, std::string>> images;
    for (const auto& info: backgroundImages) {
        if (std::string png = encodeImage(info); !png.empty()) {
            images.emplace_back(info.name.generic_string(), std::move(png));
        }
    }

    int openError = 0;
    zip_t* zip = zip_open(char_cast(filepath.u8string().c_str()), ZIP_CREATE | ZIP_TRUNCATE, &openError);
    if (!zip) {
        zip_error_t err;
        zip_error_init_with_code(&err, openError);
        appendError(FS(_F("Could not create the file \"{1}\": {2}") % filepath.u8string() % zip_error_strerror(&err)));
        zip_error_fini(&err);
        return;
    }

    auto addEntry = [&](const std::string& name, const std::string& data, zip_int32_t compression) {
        zip_source_t* source = zip_source_buffer(zip, data.data(), data.size(), 0);
        const zip_int64_t index = source ? zip_file_add(zip, name.c_str(), source, ZIP_FL_ENC_UTF_8) : -1;
        if (source && index < 0) {
            zip_source_free(source);
        }
        return index >= 0 && zip_set_file_compression(zip, static_cast<zip_uint64_t>(index), compression, 0) == 0;
    };

    // The mimetype comes first and uncompressed, so that file type detection finds it at a fixed offset. PDF, PNG and
    // recordings are compressed already.
    bool ok = addEntry("mimetype", mimetype, ZIP_CM_STORE) &&
              addEntry("META-INF/version", versionInfo, ZIP_CM_DEFLATE) &&
              addEntry("content.xml", xmlOut.data, ZIP_CM_DEFLATE) &&
              (this->previewPngBytes.empty() ||
               addEntry("thumbnails/thumbnail.png", this->previewPngBytes, ZIP_CM_STORE)) &&
              (!pdfToWrite || addEntry(PDF_ZIP_ENTRY, *pdfToWrite, ZIP_CM_STORE)) &&
              std::all_of(this->audioEntries.begin(), this->audioEntries.end(),
                          [&](const AudioEntry& e) {
                              return addEntry(std::string(e.name.begin(), e.name.end()), e.recording->getData(),
                                              ZIP_CM_STORE);
                          }) &&
              std::all_of(images.begin(), images.end(),
                          [&](const auto& image) { return addEntry(image.first, image.second, ZIP_CM_STORE); });

    if (!ok || zip_close(zip) != 0) {
        appendError(FS(_F("Could not write the file \"{1}\": {2}") % filepath.u8string() % zip_strerror(zip)));
        zip_discard(zip);
    }
}

void SaveHandler::saveTo(OutputStream* out, ProgressListener* listener) {
    writeSidecars();  // First: the XML names them
    out->write("<?xml version=\"1.0\" standalone=\"no\"?>\n");
    root->writeOut(out, listener);
}

void SaveHandler::writeSidecars() {
    if (this->target.empty()) {
        if (!backgroundImages.empty() || this->pdfStorage == PdfStorage::SIDECAR) {
            appendError(_("Could not write the attachments: the document has no file name."));
        }
        return;
    }
    if (this->pdfStorage == PdfStorage::SIDECAR) {
        if (const auto pdf = getPrunedPdf()) {
            const std::string name = writeSidecar("bg", ".pdf", *pdf);
            if (!name.empty() && this->pdfBackgroundNode) {
                this->pdfBackgroundNode->setAttrib(xoj::xml_attrs::FILENAME_STR, name);
            }
        }
    }

    for (auto& info: backgroundImages) {
        const std::string png = encodeImage(info);
        if (png.empty()) {
            continue;
        }
        const std::string name = writeSidecar(info.name.stem().string(), ".png", png);
        if (!name.empty()) {
            info.name = fs::path(name);
            for (XmlNode* node: info.nodes) {
                node->setAttrib(xoj::xml_attrs::FILENAME_STR, name);
            }
        }
    }
}

auto SaveHandler::encodeImage(const ImageInfo& info) -> std::string {
    gchar* png = nullptr;
    gsize size = 0;
    // Are we certain that does not modify the GdkPixbuf?
    if (!gdk_pixbuf_save_to_buffer(const_cast<GdkPixbuf*>(info.image.getPixbuf()), &png, &size, "png", nullptr,
                                   nullptr)) {
        appendError(FS(_F("Could not encode the background image \"{1}\".") % info.name.u8string()));
        return {};
    }
    std::string res(png, size);
    g_free(png);
    return res;
}

auto SaveHandler::writeSidecar(const std::string& stem, const std::string& extension, const std::string& data)
        -> std::string {
    auto nameOf = [&](int version) {
        return stem + (version > 1 ? "_" + std::to_string(version) : std::string()) + extension;
    };
    auto pathOf = [&](int version) { return (fs::path(this->target) += ".") += nameOf(version); };

    // An unchanged attachment keeps its file. A changed one takes the first free name: the files there belong to the
    // notebook on disk. Replacing an attachment alternates between two names, so both are always looked at.
    std::error_code ec;
    int unused = 0;  // The first version without a file
    for (int version = 1;; ++version) {
        const fs::path path = pathOf(version);
        if (fs::exists(fs::symlink_status(path, ec))) {
            if (holds(path, data)) {
                this->sidecars.push_back({stem, extension, nameOf(version)});
                return nameOf(version);
            }
        } else {
            unused = unused ? unused : version;
            if (version >= 2) {
                break;
            }
        }
    }

    const fs::path path = pathOf(unused);
    std::ofstream file(path, std::ios::binary);
    file.write(data.data(), static_cast<std::streamsize>(data.size()));
    file.close();
    if (!file || !Util::syncToDisk(path)) {
        appendError(FS(_F("Could not write background \"{1}\", {2}") % path.u8string() % g_strerror(errno)));
        fs::remove(path, ec);
        return {};
    }
    this->createdSidecars.emplace_back(path);
    this->sidecars.push_back({stem, extension, nameOf(unused)});
    return nameOf(unused);
}

void SaveHandler::discardSidecars() {
    std::error_code ec;
    for (const auto& path: this->createdSidecars) {
        fs::remove(path, ec);
    }
    this->createdSidecars.clear();
    this->sidecars.clear();
}

void SaveHandler::removeSupersededSidecars() {
    this->createdSidecars.clear();
    if (this->sidecars.empty() && this->previousImageSidecars.empty()) {
        return;
    }
    const fs::path folder = this->target.has_parent_path() ? this->target.parent_path() : fs::path(".");
    const std::u8string prefix = this->target.filename().u8string() + u8".";

    // Is `name` the file "<stem><extension>" or "<stem>_<number><extension>"? Only as writeSidecar() names them: the
    // number starts at 2 and has no leading zero. Other files are someone else's.
    auto isVersionOf = [](std::u8string_view name, const Sidecar& sidecar) {
        const std::u8string stem(sidecar.stem.begin(), sidecar.stem.end());
        const std::u8string extension(sidecar.extension.begin(), sidecar.extension.end());
        if (!name.starts_with(stem) || !name.ends_with(extension) || name.size() < stem.size() + extension.size()) {
            return false;
        }
        const auto number = name.substr(stem.size(), name.size() - stem.size() - extension.size());
        return number.empty() ||
               (number.size() > 1 && number.front() == u8'_' && number[1] != u8'0' && number != u8"_1" &&
                std::all_of(number.begin() + 1, number.end(), [](char8_t c) { return c >= u8'0' && c <= u8'9'; }));
    };

    std::vector<fs::path> superseded;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::u8string filename = it->path().filename().u8string();
        if (!filename.starts_with(prefix)) {
            continue;
        }
        const std::u8string_view name = std::u8string_view(filename).substr(prefix.size());
        const bool inUse = std::any_of(this->sidecars.begin(), this->sidecars.end(), [&](const Sidecar& s) {
            return name == std::u8string(s.name.begin(), s.name.end());
        });
        const bool old = std::any_of(this->sidecars.begin(), this->sidecars.end(),
                                     [&](const Sidecar& s) { return isVersionOf(name, s); });
        const bool linked = std::any_of(this->linkedImages.begin(), this->linkedImages.end(), [&](const fs::path& p) {
            std::error_code compareError;
            return fs::equivalent(p, it->path(), compareError);
        });
        // One which the notebook named, and does not name any more
        const bool dropped = std::any_of(this->previousImageSidecars.begin(), this->previousImageSidecars.end(),
                                         [&](const fs::path& p) {
                                             std::error_code compareError;
                                             return fs::equivalent(p, it->path(), compareError);
                                         });
        if ((old || dropped) && !inUse && !linked && !(this->keepsFile && this->keepsFile(it->path()))) {
            superseded.emplace_back(it->path());
        }
    }
    for (const auto& path: superseded) {
        fs::remove(path, ec);
    }
}

void SaveHandler::updatePrunedPdfCache(Document* doc) const {
    if (this->newlyPrunedPdf) {
        doc->storeCachedPrunedPdf(this->pdfRevision, this->referencedPdfPages, this->newlyPrunedPdf);
    }
}

void SaveHandler::updateDocumentInfo(Document* doc) {
    updatePrunedPdfCache(doc);
    if (this->pdfStorage == PdfStorage::ZIP_ENTRY) {
        // A linked PDF is embedded from now on
        doc->setPdfAttributes(doc->getPdfFilepath(), true);
    }
    std::vector<fs::path> written;
    for (const Sidecar& s: this->sidecars) {
        if (s.extension == ".png") {
            written.emplace_back((fs::path(this->target) += ".") += s.name);
        }
    }
    doc->setImageSidecars(std::move(written));
    for (auto& info: backgroundImages) {
        info.image.setFilepath(std::move(info.name));
        info.image.setAttach(true);  // Also one which was linked, but could not stay so
    }
    backgroundImages.clear();
}

auto SaveHandler::getErrorMessage() -> const std::string& { return this->errorMessage; }
