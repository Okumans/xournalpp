#include "PictureImport.h"

#include <gdk-pixbuf/gdk-pixbuf.h>  // for gdk_pixbuf_get_width
#include <glib.h>                   // for g_warning

#include "control/files/DocumentReplacer.h"         // for DocumentReplacer
#include "control/settings/PageTemplateSettings.h"  // for PageTemplateSettings
#include "gui/dialog/FileChooserFiltersHelper.h"    // for FileTypes
#include "model/BackgroundImage.h"                  // for BackgroundImage
#include "model/Document.h"                         // for Document
#include "model/DocumentWrite.h"                    // for DocumentWrite
#include "model/PageType.h"                         // for PageType
#include "model/XojPage.h"                          // for XojPage
#include "util/PathUtil.h"                          // for toDisplayName
#include "util/i18n.h"                              // for _, FS, _F
#include "util/raii/GLibGuards.h"                   // for GErrorGuard, out_ptr

namespace xoj::importing {

auto PictureImport::getName() const -> std::string { return fetch_translation(FileTypes::PNG.description); }

void PictureImport::start(const fs::path& file, ImportDone done) {
    BackgroundImage img;
    xoj::util::GErrorGuard error;
    img.loadFile(file, xoj::util::out_ptr(error));
    if (error) {
        done(ImportFailure{FS(_F("Error reading PNG file \"{1}\"") % Util::toDisplayName(file))});
        return;
    }

    // The picture is only read: the document has no file yet
    auto doc = this->documents->createNewDocument({});
    doc->setMadeFrom(file);
    PageRef page = doc->getPage(0);
    const auto write = DocumentWrite::unshared(*doc);
    // Apply correct page size
    if (GdkPixbuf* pixbuf = img.getPixbuf()) {
        page->setSize(write, gdk_pixbuf_get_width(pixbuf), gdk_pixbuf_get_height(pixbuf));
    } else {
        g_warning("PictureImport::start(): Page with image background but nullptr pixbuf");
    }
    page->setBackgroundImage(write, std::move(img));
    page->setBackgroundType(write, PageType(PageType::IMAGE));
    done(ImportedNotebook{std::move(doc), {}});
}

}  // namespace xoj::importing
