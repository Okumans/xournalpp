#include "config-features.h"  // for ENABLE_QPDF

#ifdef ENABLE_QPDF

#include <algorithm>    // for min, max
#include <array>        // for array
#include <cmath>        // for abs
#include <regex>        // for regex, sregex_iterator
#include <stdexcept>    // for runtime_error
#include <string>       // for string
#include <string_view>  // for string_view

#include <glib.h>  // for g_ascii_strtod
#include <qpdf/Pl_Buffer.hh>
#include <qpdf/QUtil.hh>

#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/i18n.h"               // for _F, FS

#include "PdfPageTransformer.h"

namespace xoj::pdf {

namespace {
using xoj::util::Point;

/// In the dictionary of the stream that draws a page as a form, where it does: [scale dx dy]. Names with the prefix of
/// an application are what the PDF format has for private data.
constexpr auto PLACEMENT_KEY = "/XOPP_Placement";
constexpr auto FORM_NAME = "/XoppPage";
constexpr int DECIMALS = 8;
/// Sizes of pages come from files with rounded numbers
constexpr double BOX_TOLERANCE = 0.01;

QPDFObjectHandle number(double value) { return QPDFObjectHandle::newReal(value, DECIMALS); }

/// In the user space of the page
struct Box {
    double left;
    double bottom;
    double right;
    double top;

    static Box spanning(Point<double> a, Point<double> b) {
        return {std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)};
    }
    static std::optional<Box> read(QPDFObjectHandle array) {
        if (!array.isArray() || array.getArrayNItems() != 4) {
            return std::nullopt;
        }
        std::array<double, 4> v{};
        for (int i = 0; i < 4; ++i) {
            auto item = array.getArrayItem(i);
            if (!item.isNumber()) {
                return std::nullopt;
            }
            v[static_cast<size_t>(i)] = item.getNumericValue();
        }
        return spanning({v[0], v[1]}, {v[2], v[3]});
    }
    QPDFObjectHandle toArray() const {
        return QPDFObjectHandle::newArray({number(left), number(bottom), number(right), number(top)});
    }
    bool isEmpty() const { return left >= right || bottom >= top; }
    bool isNear(const Box& o) const {
        return std::abs(left - o.left) < BOX_TOLERANCE && std::abs(bottom - o.bottom) < BOX_TOLERANCE &&
               std::abs(right - o.right) < BOX_TOLERANCE && std::abs(top - o.top) < BOX_TOLERANCE;
    }
};

/// What viewers show of the page
Box visibleBox(QPDFObjectHandle page) {
    const Box media = Box::read(page.getKey("/MediaBox")).value_or(Box{0, 0, 612, 792});
    if (const auto crop = Box::read(page.getKey("/CropBox"))) {
        const Box common{std::max(media.left, crop->left), std::max(media.bottom, crop->bottom),
                         std::min(media.right, crop->right), std::min(media.top, crop->top)};
        if (!common.isEmpty()) {
            return common;
        }
    }
    return media;
}

int rotationOf(QPDFObjectHandle page) {
    auto rotate = page.getKey("/Rotate");
    return rotate.isInteger() ? normalizeDegrees(static_cast<int>(rotate.getIntValue() % 360)) : 0;
}

/// @param p On the page as displayed: from its top left corner, y downwards
Point<double> toUserSpace(Point<double> p, const Box& box, int rotation) {
    switch (rotation) {
        case 90:
            return {box.left + p.y, box.bottom + p.x};
        case 180:
            return {box.right - p.x, box.bottom + p.y};
        case 270:
            return {box.right - p.y, box.top - p.x};
        default:
            return {box.left + p.x, box.top - p.y};
    }
}

/// Where the page draws its content as a form, if it does
std::optional<PdfPlacement> formPlacement(QPDFObjectHandle page) {
    const auto contents = page.getPageContents();
    if (contents.size() != 1) {
        return std::nullopt;
    }
    auto stream = contents.front();
    auto values = stream.getDict().getKey(PLACEMENT_KEY);
    if (!values.isArray() || values.getArrayNItems() != 3) {
        return std::nullopt;
    }
    return PdfPlacement{values.getArrayItem(0).getNumericValue(), values.getArrayItem(1).getNumericValue(),
                        values.getArrayItem(2).getNumericValue()};
}

void drawForm(QPDF& pdf, QPDFObjectHandle page, const PdfPlacement& p) {
    auto text = [](double value) { return QUtil::double_to_string(value, DECIMALS); };
    auto stream = QPDFObjectHandle::newStream(&pdf, "q " + text(p.scale) + " 0 0 " + text(p.scale) + " " + text(p.dx) +
                                                            " " + text(p.dy) + " cm " + FORM_NAME + " Do Q\n");
    stream.getDict().replaceKey(PLACEMENT_KEY,
                                QPDFObjectHandle::newArray({number(p.scale), number(p.dx), number(p.dy)}));
    page.replaceKey("/Contents", stream);
}

/// Replaces the numbers in an array, also in arrays within it. The function gets a number and its position.
template <typename Function>
QPDFObjectHandle mapNumbers(QPDFObjectHandle value, const Function& f, size_t position = 0) {
    if (value.isNumber()) {
        return number(f(value.getNumericValue(), position));
    }
    if (value.isArray()) {
        std::vector<QPDFObjectHandle> items;
        for (auto item: value.getArrayAsVector()) {
            items.push_back(mapNumbers(item, f, items.size()));
        }
        return QPDFObjectHandle::newArray(items);
    }
    return value;
}

template <typename Function>
void mapKeys(QPDFObjectHandle dict, std::initializer_list<const char*> keys, const Function& f) {
    for (const char* key: keys) {
        if (dict.hasKey(key)) {
            dict.replaceKey(key, mapNumbers(dict.getKey(key), f));
        }
    }
}

/// "/Helv 12 Tf 0 g": the size before Tf
std::string scaleFontSize(const std::string& appearance, double factor) {
    static const std::regex size(R"((\d*\.?\d+)(\s+Tf\b))");
    std::string res;
    size_t done = 0;
    for (std::sregex_iterator it(appearance.begin(), appearance.end(), size), end; it != end; ++it) {
        res += appearance.substr(done, static_cast<size_t>(it->position()) - done);
        res += QUtil::double_to_string(g_ascii_strtod((*it)[1].str().c_str(), nullptr) * factor, 4);
        res += (*it)[2].str();
        done = static_cast<size_t>(it->position() + it->length());
    }
    return res + appearance.substr(done);
}

/// The appearance streams follow the rectangle by themselves
void placeAnnotation(QPDFObjectHandle annotation, const PdfPlacement& p) {
    if (!annotation.isDictionary()) {
        return;
    }
    const auto point = [&p](double v, size_t i) { return i % 2 == 0 ? p.x(v) : p.y(v); };  // x, y, x, y, ...
    const auto length = [&p](double v, size_t) { return v * p.scale; };
    mapKeys(annotation, {"/Rect", "/QuadPoints", "/Vertices", "/InkList", "/L", "/CL"}, point);
    if (p.scale == 1.0) {
        return;
    }
    mapKeys(annotation, {"/RD", "/LL", "/LLE", "/LLO", "/Border"}, length);
    if (auto style = annotation.getKey("/BS"); style.isDictionary()) {
        style = style.shallowCopy();
        mapKeys(style, {"/W"}, length);
        annotation.replaceKey("/BS", style);
    }
    if (auto appearance = annotation.getKey("/DA"); appearance.isString()) {
        annotation.replaceKey("/DA", QPDFObjectHandle::newString(scaleFontSize(appearance.getStringValue(), p.scale)));
    }
}
}  // namespace

PdfPageTransformer::PdfPageTransformer(QPDF& pdf): pdf(pdf), helper(pdf) {
    this->helper.pushInheritedAttributesToPage();
    this->pages = this->helper.getAllPages();
}

size_t PdfPageTransformer::transform(const PdfPageTransform& t) {
    if (t.page >= this->pages.size()) {
        throw std::runtime_error(
                FS(_F("There is no page {1} in a PDF of {2} pages.") % (t.page + 1) % this->pages.size()));
    }
    auto oh = this->pages[t.page].getObjectHandle();
    const Box before = visibleBox(oh);
    const int rotation = rotationOf(oh);
    const double scale = std::abs(t.transform.scale - 1.0) < 1e-9 ? 1.0 : t.transform.scale;

    // The new page, seen from the old one
    const auto corner = t.transform.invert({0.0, 0.0});
    const auto opposite = t.transform.invert({t.transform.size.width, t.transform.size.height});
    const Box after = Box::spanning(toUserSpace(corner, before, rotation), toUserSpace(opposite, before, rotation));
    const bool resized = scale != 1.0 || !after.isNear(before);

    if (resized) {
        useForm(this->pages[t.page]);  // Before copying, so that the copy shares it
    }
    QPDFPageObjectHelper page = t.copy ? appendCopyOf(t.page) : this->pages[t.page];
    oh = page.getObjectHandle();

    if (resized) {
        const PdfPlacement placement{scale, -after.left * scale, -after.bottom * scale};
        place(page, placement);
        if (!t.copy) {
            auto& sum = this->placedPages[oh.getObjGen()];
            sum = sum.then(placement);
        }
        oh.replaceKey("/MediaBox",
                      Box{0, 0, (after.right - after.left) * scale, (after.top - after.bottom) * scale}.toArray());
        // They default to the MediaBox, and made sense for the old page only
        for (const char* key: {"/CropBox", "/TrimBox", "/BleedBox", "/ArtBox", "/Thumb"}) {
            oh.removeKey(key);
        }
    }
    if (t.transform.degreesCW != 0) {
        page.rotatePage(t.transform.degreesCW, true);
    }
    return t.copy ? this->pages.size() - 1 : t.page;
}

QPDFPageObjectHelper PdfPageTransformer::appendCopyOf(size_t n) {
    auto original = this->pages[n].getObjectHandle();
    original.makeResourcesIndirect(this->pdf);
    auto copy = this->pages[n].shallowCopyPage();
    this->helper.addPage(copy, false);
    this->pages.push_back(copy);
    if (original.getKey("/Annots").isArray()) {
        // Otherwise both pages have the same annotations, and changing those of one page changes the other
        if (!this->forms) {
            this->forms.emplace(this->pdf);
        }
        this->forms->fixCopiedAnnotations(copy.getObjectHandle(), original, *this->forms);
    }
    return copy;
}

void PdfPageTransformer::useForm(QPDFPageObjectHelper& page) {
    auto oh = page.getObjectHandle();
    const auto contents = oh.getPageContents();
    if (contents.empty() || formPlacement(oh)) {
        return;
    }
    auto idsOf = [](const std::vector<QPDFObjectHandle>& streams) {
        ContentIds ids;
        for (const auto& s: streams) {
            ids.push_back(s.getObjGen());
        }
        return ids;
    };
    if (!this->pagesByContent) {
        this->pagesByContent.emplace();
        for (size_t i = 0; i < this->pages.size(); ++i) {
            (*this->pagesByContent)[idsOf(this->pages[i].getObjectHandle().getPageContents())].push_back(i);
        }
    }

    const Box box = visibleBox(oh);
    auto resources = oh.getKey("/Resources");
    const std::string resourceNames = resources.unparse();

    auto form = QPDFObjectHandle::newStream(&this->pdf);
    if (contents.size() == 1) {
        // As it is in the file: no need to unpack it
        auto stream = contents.front();
        form.replaceStreamData(stream.getRawStreamData(), stream.getDict().getKey("/Filter"),
                               stream.getDict().getKey("/DecodeParms"));
    } else {
        Pl_Buffer joined("page contents");
        page.pipeContents(&joined);
        form.replaceStreamData(joined.getBufferSharedPointer(), QPDFObjectHandle::newNull(),
                               QPDFObjectHandle::newNull());
    }
    auto dict = form.getDict();
    dict.replaceKey("/Type", QPDFObjectHandle::newName("/XObject"));
    dict.replaceKey("/Subtype", QPDFObjectHandle::newName("/Form"));
    dict.replaceKey("/BBox", box.toArray());
    dict.replaceKey("/Resources", resources);

    // Pages that already share the content go on sharing it. Otherwise the file would grow by it.
    for (size_t i: (*this->pagesByContent)[idsOf(contents)]) {
        auto other = this->pages[i].getObjectHandle();
        if (other.getObjGen() != oh.getObjGen() &&
            (!visibleBox(other).isNear(box) || other.getKey("/Resources").unparse() != resourceNames)) {
            continue;
        }
        auto xobjects = QPDFObjectHandle::newDictionary();
        xobjects.replaceKey(FORM_NAME, form);
        auto own = QPDFObjectHandle::newDictionary();
        own.replaceKey("/XObject", xobjects);
        other.replaceKey("/Resources", own);
        drawForm(this->pdf, other, {});
    }
}

void PdfPageTransformer::place(QPDFPageObjectHelper& page, const PdfPlacement& placement) {
    auto oh = page.getObjectHandle();
    if (const auto old = formPlacement(oh)) {
        drawForm(this->pdf, oh, old->then(placement));
    }
    if (auto annotations = oh.getKey("/Annots"); annotations.isArray()) {
        for (auto annotation: annotations.getArrayAsVector()) {
            placeAnnotation(annotation, placement);
        }
    }
}

void PdfPageTransformer::placeDestinations(QPDFObjectHandle object) {
    if (object.isStream()) {
        object = object.getDict();
    }
    if (object.isDictionary()) {
        for (auto& [key, value]: object.getDictAsMap()) {
            if (!value.isIndirect()) {
                placeDestinations(value);
            }
        }
        return;
    }
    if (!object.isArray()) {
        return;
    }
    const int count = object.getArrayNItems();
    if (count >= 3 && object.getArrayItem(0).isIndirect() && object.getArrayItem(1).isName()) {
        const auto page = this->placedPages.find(object.getArrayItem(0).getObjGen());
        // What the numbers after the page and the name are
        static const std::map<std::string, std::string_view> kinds = {
                {"/XYZ", "xy"}, {"/FitH", "y"}, {"/FitV", "x"}, {"/FitR", "xyxy"}, {"/FitBH", "y"}, {"/FitBV", "x"}};
        const auto kind = kinds.find(object.getArrayItem(1).getName());
        if (page != this->placedPages.end() && kind != kinds.end()) {
            int i = 2;
            for (char axis: kind->second) {
                if (i < count) {
                    const auto& p = page->second;
                    object.setArrayItem(i, mapNumbers(object.getArrayItem(i),
                                                      [&](double v, size_t) { return axis == 'x' ? p.x(v) : p.y(v); }));
                }
                ++i;
            }
            return;
        }
    }
    for (int i = 0; i < count; ++i) {
        if (auto item = object.getArrayItem(i); !item.isIndirect()) {
            placeDestinations(item);
        }
    }
}

void PdfPageTransformer::finish() {
    if (this->placedPages.empty()) {
        return;
    }
    // Destinations can be anywhere: bookmarks, links, named destinations, actions
    for (auto object: this->pdf.getAllObjects()) {
        placeDestinations(object);
    }
}

}  // namespace xoj::pdf

#endif
