#include "config-features.h"  // for ENABLE_QPDF

#ifdef ENABLE_QPDF

#include <set>

#include <qpdf/DLL.h>
#if QPDF_MAJOR_VERSION == 11
#define POINTERHOLDER_TRANSITION 4  // Only used for QPDF 11
#endif
#include <qpdf/QPDFPageObjectHelper.hh>

#include "QPdfLeftOutPages.h"

namespace {

using Ids = std::set<QPDFObjGen>;

bool isIn(QPDFObjectHandle object, const Ids& ids) { return object.isIndirect() && ids.count(object.getObjGen()) > 0; }

std::vector<QPDFObjectHandle> arrayItems(QPDFObjectHandle dictionary, const char* key) {
    auto array = dictionary.getKey(key);
    return array.isArray() ? array.getArrayAsVector() : std::vector<QPDFObjectHandle>{};
}

class LeftOut {
public:
    LeftOut(Ids pages, Ids annotations): pages(std::move(pages)), annotations(std::move(annotations)) {}

    /// Goes through the form fields and their widgets. Returns whether anything of this one is left
    bool pruneField(QPDFObjectHandle field) {
        if (field.isIndirect() && !seen.insert(field.getObjGen()).second) {
            return true;
        }
        bool left = !isIn(field, annotations);
        if (auto kids = arrayItems(field, "/Kids"); !kids.empty()) {
            std::vector<QPDFObjectHandle> keptKids;
            for (auto& kid: kids) {
                if (pruneField(kid)) {
                    keptKids.push_back(kid);
                }
            }
            left = !keptKids.empty();
            if (left && keptKids.size() != kids.size()) {
                field.replaceKey("/Kids", QPDFObjectHandle::newArray(keptKids));
            }
        }
        if (!left) {
            drop(field);
        }
        return left;
    }

    /**
     * Goes through the structure tree. Returns whether anything of this element is left
     * @param onLeftOutPage whether the content the element marks by number is on a left out page
     */
    bool pruneElement(QPDFObjectHandle element, bool onLeftOutPage) {
        if (element.isIndirect() && !seen.insert(element.getObjGen()).second) {
            return true;
        }
        if (element.hasKey("/Pg")) {
            onLeftOutPage = isIn(element.getKey("/Pg"), pages);
        }
        auto k = element.getKey("/K");
        const auto kids = k.isArray() ? k.getArrayAsVector() :
                          k.isNull()  ? std::vector<QPDFObjectHandle>{} :
                                        std::vector<QPDFObjectHandle>{k};
        if (kids.empty()) {
            const bool left = !(element.hasKey("/Pg") && onLeftOutPage);
            if (!left) {
                drop(element);
            }
            return left;
        }

        std::vector<QPDFObjectHandle> keptKids;
        for (auto kid: kids) {
            bool left = true;
            if (kid.isInteger()) {
                left = !onLeftOutPage;
            } else if (kid.isDictionary()) {
                const bool otherPage = kid.hasKey("/Pg");
                const bool gone = otherPage ? isIn(kid.getKey("/Pg"), pages) : onLeftOutPage;
                auto type = kid.getKey("/Type");
                if (type.isNameAndEquals("/MCR")) {
                    left = !gone;
                } else if (type.isNameAndEquals("/OBJR")) {
                    left = !gone && !isIn(kid.getKey("/Obj"), annotations);
                } else {
                    left = pruneElement(kid, onLeftOutPage);
                }
            }
            if (left) {
                keptKids.push_back(kid);
            }
        }

        if (keptKids.empty()) {
            drop(element);
            return false;
        }
        if (keptKids.size() != kids.size()) {
            element.replaceKey("/K", QPDFObjectHandle::newArray(keptKids));
            // They tell in words what was there
            for (const char* key: {"/ActualText", "/Alt", "/E"}) {
                element.removeKey(key);
            }
        }
        return true;
    }

    /// The objects which are to become null
    std::vector<QPDFObjGen> dropped;

private:
    void drop(QPDFObjectHandle object) {
        if (object.isIndirect()) {
            dropped.push_back(object.getObjGen());
        }
    }

    Ids pages;
    Ids annotations;
    Ids seen;
};

void pruneForm(QPDF& pdf, LeftOut& leftOut) {
    auto form = pdf.getRoot().getKey("/AcroForm");
    if (!form.isDictionary()) {
        return;
    }
    const size_t before = leftOut.dropped.size();
    std::vector<QPDFObjectHandle> fields;
    for (auto& field: arrayItems(form, "/Fields")) {
        if (leftOut.pruneField(field)) {
            fields.push_back(field);
        }
    }
    if (leftOut.dropped.size() == before) {
        return;
    }
    form.replaceKey("/Fields", QPDFObjectHandle::newArray(fields));
    // The XFA form holds the values of all fields once more
    for (const char* key: {"/XFA", "/CO"}) {
        form.removeKey(key);
    }
}

void pruneStructure(QPDF& pdf, LeftOut& leftOut) {
    auto root = pdf.getRoot().getKey("/StructTreeRoot");
    if (!root.isDictionary()) {
        return;
    }
    auto k = root.getKey("/K");
    std::vector<QPDFObjectHandle> kids = k.isArray() ? k.getArrayAsVector() : std::vector<QPDFObjectHandle>{};
    if (k.isDictionary()) {
        kids.push_back(k);
    }
    std::vector<QPDFObjectHandle> keptKids;
    for (auto& kid: kids) {
        if (kid.isDictionary() && leftOut.pruneElement(kid, false)) {
            keptKids.push_back(kid);
        }
    }
    if (keptKids.size() != kids.size()) {
        root.replaceKey("/K", QPDFObjectHandle::newArray(keptKids));
    }
}

/// The images and forms which a page lists
std::vector<QPDFObjectHandle> xObjectsOf(QPDFObjectHandle page) {
    std::vector<QPDFObjectHandle> res;
    auto resources = page.getKey("/Resources");
    if (auto xObjects = resources.isDictionary() ? resources.getKey("/XObject") : QPDFObjectHandle::newNull();
        xObjects.isDictionary()) {
        for (const auto& key: xObjects.getKeys()) {
            res.push_back(xObjects.getKey(key));
        }
    }
    return res;
}

/// Takes everything off a page which is seen or clicked. Its size and its place stay.
void blank(QPDFObjectHandle page) {
    page.replaceKey("/Resources", QPDFObjectHandle::newDictionary());
    for (const char* key: {"/Contents", "/Annots", "/Thumb", "/Group", "/AA", "/B", "/PieceInfo", "/Metadata", "/AF"}) {
        page.removeKey(key);
    }
}

}  // namespace

namespace xoj::pdf {

void leaveOutPages(QPDF& pdf, std::vector<QPDFObjectHandle> kept, std::vector<QPDFObjectHandle> removed,
                   std::vector<QPDFObjectHandle> blanked) {
    if (removed.empty() && blanked.empty()) {
        return;
    }
    pdf.pushInheritedAttributesToPage();

    Ids liveAnnotations;
    for (auto& page: kept) {
        for (auto& annotation: arrayItems(page, "/Annots")) {
            if (annotation.isIndirect()) {
                liveAnnotations.insert(annotation.getObjGen());
            }
        }
    }

    Ids leftOutPages;
    Ids leftOutAnnotations;
    Ids leftOutXObjects;
    for (const auto* list: {&removed, &blanked}) {
        for (auto page: *list) {
            leftOutPages.insert(page.getObjGen());
            for (auto& annotation: arrayItems(page, "/Annots")) {
                if (annotation.isIndirect() && !liveAnnotations.count(annotation.getObjGen())) {
                    leftOutAnnotations.insert(annotation.getObjGen());
                }
            }
            for (auto& xObject: xObjectsOf(page)) {
                if (xObject.isIndirect()) {
                    leftOutXObjects.insert(xObject.getObjGen());
                }
            }
        }
    }

    LeftOut leftOut(leftOutPages, leftOutAnnotations);
    pruneForm(pdf, leftOut);
    pruneStructure(pdf, leftOut);

    // A page may list images it does not draw, as when all pages share one list
    for (auto& page: kept) {
        for (auto& xObject: xObjectsOf(page)) {
            if (isIn(xObject, leftOutXObjects)) {
                QPDFPageObjectHelper(page).removeUnreferencedResources();
                break;
            }
        }
    }

    for (auto& page: blanked) {
        blank(page);
    }

    // Whatever still refers to them gets null
    for (auto& page: removed) {
        pdf.replaceObject(page.getObjGen(), QPDFObjectHandle::newNull());
    }
    for (const auto& id: leftOutAnnotations) {
        pdf.replaceObject(id, QPDFObjectHandle::newNull());
    }
    for (const auto& id: leftOut.dropped) {
        pdf.replaceObject(id, QPDFObjectHandle::newNull());
    }
}

}  // namespace xoj::pdf

#endif
