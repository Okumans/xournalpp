#include "SaveHandler.h"

#include <cinttypes>  // for PRIx32
#include <cstdint>    // for uint32_t
#include <cstdio>     // for sprintf, size_t
#include <string>     // for string
#include <utility>    // for pair
#include <vector>     // for vector

#include <cairo.h>                  // for cairo_surface_t
#include <gdk-pixbuf/gdk-pixbuf.h>  // for gdk_pixbuf_save
#include <glib.h>                   // for g_free, g_strdup_printf

#include "control/pagetype/PageTypeHandler.h"  // for PageTypeHandler
#include "control/xml/XmlImageNode.h"          // for XmlImageNode
#include "control/xml/XmlNode.h"               // for XmlNode
#include "control/xml/XmlPointNode.h"          // for XmlPointNode
#include "control/xml/XmlTexNode.h"            // for XmlTexNode
#include "control/xml/XmlTextNode.h"           // for XmlTextNode
#include "control/xojfile/XmlAttrs.h"          // for xml_attrs
#include "control/xojfile/XmlTags.h"           // for xml_tags
#include "control/xojfile/XmlValues.h"         // for xml_values
#include "model/AudioContent.h"                // for AudioContent
#include "model/BackgroundImage.h"             // for BackgroundImage
#include "model/Document.h"                    // for Document
#include "model/Element.h"                     // for Element, ELEMENT_IMAGE
#include "model/Font.h"                        // for XojFont
#include "model/Image.h"                       // for Image
#include "model/Layer.h"                       // for Layer
#include "model/LineStyle.h"                   // for LineStyle
#include "model/Link.h"                        // for Link
#include "model/PageType.h"                    // for PageType
#include "model/Point.h"                       // for Point
#include "model/Shape.h"
#include "model/ShapeBinding.h"       // for bindTargetGeometry
#include "model/ShapeFlatten.h"       // for flattenToElements
#include "model/Stroke.h"             // for Stroke, StrokeCapStyle
#include "model/StrokeStyle.h"        // for StrokeStyle
#include "model/TexImage.h"           // for TexImage
#include "model/Text.h"               // for Text
#include "model/XojPage.h"            // for XojPage
#include "pdf/base/XojPdfDocument.h"  // for XojPdfDocument
#include "util/Assert.h"              // for xoj_assert
#include "util/OutputStream.h"        // for GzOutputStream, Output...
#include "util/PathUtil.h"            // for clearExtensions, normalizeAssetPath
#include "util/PlaceholderString.h"   // for PlaceholderString
#include "util/i18n.h"                // for FS, _F

#include "config.h"  // for FILE_FORMAT_VERSION
#include "filesystem.h"


static constexpr auto& TAG_NAMES = xoj::xml_tags::NAMES;
using TagType = xoj::xml_tags::Type;

SaveHandler::SaveHandler() {
    this->firstPdfPageVisited = false;
    this->attachBgId = 1;
}

void SaveHandler::prepareSave(const Document* doc, const fs::path& target) {
    if (this->root) {
        // cleanup old data
        backgroundImages.clear();
    }

    this->firstPdfPageVisited = false;
    this->attachBgId = 1;

    root.reset(new XmlNode(TAG_NAMES[TagType::XOURNAL]));

    writeHeader();

    auto preview = doc->getPreview();
    if (preview) {
        auto* image = new XmlImageNode(TAG_NAMES[TagType::PREVIEW]);
        image->setImage(preview.get());
        this->root->addChild(image);
    }

    for (size_t i = 0; i < doc->getPageCount(); i++) {
        PageRef p = doc->getPage(i);
        p->getBackgroundImage().clearSaveState();
    }

    for (size_t i = 0; i < doc->getPageCount(); i++) {
        PageRef p = doc->getPage(i);
        visitPage(root.get(), p, doc, static_cast<int>(i), target);
    }
}

int SaveHandler::fileFormatVersion() const { return FILE_FORMAT_VERSION; }

void SaveHandler::writeHeader() {
    this->root->setAttrib(xoj::xml_attrs::CREATOR_STR, PROJECT_STRING);
    this->root->setAttrib(xoj::xml_attrs::FILEVERSION_STR, fileFormatVersion());
    this->root->addChild(new XmlTextNode(TAG_NAMES[TagType::TITLE],
                                         std::string{"Xournal++ document - see "} + PROJECT_HOMEPAGE_URL));
}

auto SaveHandler::getColorStr(Color c, unsigned char alpha) -> std::string {
    char str[10];
    sprintf(str, "#%08" PRIx32, uint32_t(c) << 8U | alpha);
    std::string color(str);
    return color;
}

void SaveHandler::writeAudio(XmlNode* node, const AudioContent& audio) {
    if (!audio.getAudioFilename().empty()) {
        /** set stroke timestamp value to the XmlPointNode */
        node->setAttrib(xoj::xml_attrs::TIMESTAMP_STR, audio.getTimestamp());
        auto audioFilename = audio.getAudioFilename().generic_u8string();
        node->setAttrib(xoj::xml_attrs::AUDIO_FILENAME_STR, audioFilename);
    }
}

void SaveHandler::visitStroke(XmlPointNode* stroke, const Stroke* s) {
    StrokeTool t = s->getToolType();

    unsigned char alpha = 0xff;

    if (t >= StrokeTool::NAMES.size()) {
        g_warning("Unknown StrokeTool::Value: %d", static_cast<unsigned int>(t));
        t = StrokeTool::PEN;
    }

    stroke->setAttrib(xoj::xml_attrs::TOOL_STR, StrokeTool::NAMES[t]);

    if (t == StrokeTool::PEN) {
        writeAudio(stroke, *s);
    } else if (t == StrokeTool::HIGHLIGHTER) {
        alpha = 0x7f;
    }

    stroke->setAttrib(xoj::xml_attrs::COLOR_STR, getColorStr(s->getColor(), alpha).c_str());

    const auto& pts = s->getPointVector();

    stroke->setPoints(pts);

    if (s->hasPressure()) {
        std::vector<double> values;
        values.reserve(pts.size() + 1);
        values.emplace_back(s->getWidth());
        std::transform(pts.begin(), pts.end() - 1, std::back_inserter(values), [](const Point& p) { return p.z; });
        stroke->setAttrib(xoj::xml_attrs::WIDTH_STR, std::move(values));
    } else {
        stroke->setAttrib(xoj::xml_attrs::WIDTH_STR, s->getWidth());
    }

    visitStrokeExtended(stroke, s);
}

/**
 * Export the fill attributes
 */
void SaveHandler::visitStrokeExtended(XmlPointNode* stroke, const Stroke* s) {
    if (s->getFill() != -1) {
        stroke->setAttrib(xoj::xml_attrs::FILL_STR, s->getFill());
    }

    StrokeCapStyle capStyle = s->getStrokeCapStyle();

    if (capStyle >= StrokeCapStyle::NAMES.size()) {
        g_warning("Unknown stroke cap type: %d", static_cast<int>(capStyle));
        capStyle = StrokeCapStyle::ROUND;
    }

    stroke->setAttrib(xoj::xml_attrs::CAPSTYLE_STR, StrokeCapStyle::NAMES[capStyle]);

    if (s->getLineStyle().hasDashes()) {
        stroke->setAttrib(xoj::xml_attrs::STYLE_STR, StrokeStyle::formatStyle(s->getLineStyle()));
    }
}

static inline std::vector<double> makeMatrixVector(const RectangularElement& e) {
    const auto& m = e.getTransformation();
    return std::vector<double>{m.xx, m.yx, m.xy, m.yy, m.shift.x, m.shift.y};
}

static inline bool nearEnough(double a, double b) { return std::abs(a - b) < 1e-8; };

static inline bool isMatrixHomogeneousScaling(const RectangularElement& e) {
    const auto& m = e.getTransformation();
    return nearEnough(m.yx, 0.) && nearEnough(m.xy, 0.) && nearEnough(m.xx, m.yy) && m.xx > 0.;
}

static inline bool isMatrixPositiveScaling(const RectangularElement& e) {
    const auto& m = e.getTransformation();
    return nearEnough(m.yx, 0.) && nearEnough(m.xy, 0.) && m.xx > 0.;
}

static bool isBmp(const Image& i) { return i.getProbeInfo().format == xoj::media::ImageFormat::Bmp; }

void SaveHandler::visitImage(XmlImageNode* image, const Image* i) {
    if (i->hasData() && !isBmp(*i)) {
        image->setImageData(i->getSharedData());
    } else {
        auto surface = i->getStaticImage();
        image->setImage(surface.get());
    }
}

void SaveHandler::visitShape(XmlNode* layer, const Shape* s) {
    namespace attrs = xoj::xml_attrs;
    const auto& style = s->getStyle();

    auto* node = new XmlNode(TAG_NAMES[TagType::SHAPE]);
    layer->addChild(node);
    if (!s->isClosed()) {
        auto* pointNode = new XmlPointNode(TAG_NAMES[TagType::POINTS]);
        std::vector<Point> pts;
        pts.reserve(s->getPoints().size());
        for (const auto& p: s->getPoints()) {
            pts.emplace_back(p.x, p.y);
        }
        pointNode->setPoints(std::move(pts));
        node->addChild(pointNode);
    }
    // The label always comes after the points. Its position is not stored: it follows from the geometry
    if (const Text* label = s->getLabel(); label && !label->getText().empty()) {
        auto* labelNode = new XmlTextNode(TAG_NAMES[TagType::LABEL], label->getText());
        node->addChild(labelNode);
        const XojFont& f = label->getFont();
        labelNode->setAttrib(attrs::FONT_STR, f.getName().c_str());
        labelNode->setAttrib(attrs::SIZE_STR, f.getSize());
        labelNode->setAttrib(attrs::COLOR_STR, getColorStr(label->getColor()).c_str());
        if (auto styles = label->serializeStyleRuns(); !styles.empty()) {
            labelNode->setAttrib(attrs::STYLES_STR, styles);
        }
        // Centred is the default of a label
        if (auto al = label->getAlign(); al != TextAlignment::CENTER) {
            labelNode->setAttrib(attrs::ALIGN_STR, TextAlignment::NAMES[al]);
        }
    }

    char idStr[17];
    snprintf(idStr, sizeof(idStr), "%016" PRIx64, static_cast<uint64_t>(s->getId()));
    node->setAttrib(attrs::ID_STR, idStr);
    node->setAttrib(attrs::KIND_STR, std::string(toString(s->getKind())));
    node->setAttrib(attrs::COLOR_STR, getColorStr(s->getColor(), s->getColor().alpha));
    node->setAttrib(attrs::WIDTH_STR, style.width);
    if (style.lineStyle.hasDashes()) {
        node->setAttrib(attrs::STYLE_STR, StrokeStyle::formatStyle(style.lineStyle));
    }

    if (s->isClosed()) {
        if (style.fill) {
            node->setAttrib(attrs::FILL_STR, getColorStr(*style.fill, style.fill->alpha));
        }
        node->setAttrib(attrs::CORNERS_STR, std::string(toString(style.corners)));
        const auto& f = s->getFrame();
        node->setAttrib(attrs::X_COORD_STR, f.centre.x);
        node->setAttrib(attrs::Y_COORD_STR, f.centre.y);
        node->setAttrib(attrs::W_STR, f.width);
        node->setAttrib(attrs::H_STR, f.height);
        node->setAttrib(attrs::ANGLE_STR, f.angle);
    } else {
        node->setAttrib(attrs::PATH_STR, std::string(toString(style.pathMode)));
        node->setAttrib(attrs::HEADS_STR,
                        std::string(toString(style.startHead)) + " " + std::string(toString(style.endHead)));
        // Only a binding to a shape of this layer is written: one to a target that is gone (dormant) is not
        for (const auto& [end, name, anchorName]:
             {std::tuple{ShapeEnd::Start, attrs::START_STR, attrs::START_ANCHOR_STR},
              std::tuple{ShapeEnd::End, attrs::END_STR, attrs::END_ANCHOR_STR}}) {
            const ShapeBinding& binding = s->getBinding(end);
            if (binding.target != 0 && this->layerShapeTargets.contains(binding.target)) {
                char targetStr[17];
                snprintf(targetStr, sizeof(targetStr), "%016" PRIx64, static_cast<uint64_t>(binding.target));
                node->setAttrib(name, targetStr);
                if (binding.anchor) {
                    char uBuf[G_ASCII_DTOSTR_BUF_SIZE];
                    char vBuf[G_ASCII_DTOSTR_BUF_SIZE];
                    g_ascii_dtostr(uBuf, sizeof(uBuf), binding.anchor->x);
                    g_ascii_dtostr(vBuf, sizeof(vBuf), binding.anchor->y);
                    node->setAttrib(anchorName, std::string(uBuf) + "," + vBuf);
                }
            }
        }
    }
    if (style.opacity < 1.0) {
        char opacityStr[G_ASCII_DTOSTR_BUF_SIZE];
        g_ascii_formatd(opacityStr, sizeof(opacityStr), "%.3g", style.opacity);
        node->setAttrib(attrs::OPACITY_STR, opacityStr);
    }
    writeAudio(node, *s);
}

void SaveHandler::visitShapeAsStrokes(XmlNode* layer, const Shape* s) {
    for (const auto& e: xoj::shape::flattenToElements(*s)) {
        if (e->getType() == ELEMENT_TEXT) {
            // The label of the shape
            visitText(layer, dynamic_cast<const Text*>(e.get()));
            continue;
        }
        const auto* flat = dynamic_cast<const Stroke*>(e.get());
        // Only strokes and texts can be written here: any other kind of flattened element needs its own tag
        xoj_assert(flat);
        auto* stroke = new XmlPointNode(TAG_NAMES[TagType::STROKE]);
        layer->addChild(stroke);
        visitStroke(stroke, flat);
    }
}

void SaveHandler::visitText(XmlNode* layer, const Text* t) {
    if (t->getText().empty()) {
        g_warning("Trying to save an empty Text element. Discarding it!");
        return;
    }
    auto* text = new XmlTextNode(TAG_NAMES[TagType::TEXT], t->getText());
    layer->addChild(text);

    if (t->getId() != 0 && this->referencedTargets.contains(t->getId())) {
        char idStr[17];
        snprintf(idStr, sizeof(idStr), "%016" PRIx64, static_cast<uint64_t>(t->getId()));
        text->setAttrib(xoj::xml_attrs::ID_STR, idStr);
    }

    const XojFont& f = t->getFont();

    text->setAttrib(xoj::xml_attrs::FONT_STR, f.getName().c_str());
    if (isMatrixHomogeneousScaling(*t)) {
        // Save as file version 4 for backward compatibility
        text->setAttrib(xoj::xml_attrs::SIZE_STR, t->getTransformation().xx * f.getSize());
        const auto& origin = t->getTransformation().shift;
        text->setAttrib(xoj::xml_attrs::X_COORD_STR, origin.x);
        text->setAttrib(xoj::xml_attrs::Y_COORD_STR, origin.y);
    } else {
        text->setAttrib(xoj::xml_attrs::SIZE_STR, f.getSize());
        text->setAttrib(xoj::xml_attrs::MATRIX_STR, makeMatrixVector(*t));
    }
    text->setAttrib(xoj::xml_attrs::COLOR_STR, getColorStr(t->getColor()).c_str());
    if (auto styles = t->serializeStyleRuns(); !styles.empty()) {
        text->setAttrib(xoj::xml_attrs::STYLES_STR, styles);
    }
    if (auto w = t->getWrap(); w != Text::NO_WRAP) {
        text->setAttrib(xoj::xml_attrs::WRAP_STR, w);
    }
    if (auto al = t->getAlign(); al != TextAlignment::LEFT) {
        text->setAttrib(xoj::xml_attrs::ALIGN_STR, TextAlignment::NAMES[al]);
    }
    if (t->getJustify()) {
        text->setAttrib(xoj::xml_attrs::JUSTIFY_STR, xoj::xml_values::TRUE_STR);
    }

    writeAudio(text, *t);
}

void SaveHandler::visitLayer(XmlNode* page, const Layer* l) {
    auto* layer = new XmlNode(TAG_NAMES[TagType::LAYER]);
    page->addChild(layer);
    if (l->hasName()) {
        layer->setAttrib(xoj::xml_attrs::NAME_STR, l->getName().c_str());
    }

    this->layerShapeTargets.clear();
    this->referencedTargets.clear();
    for (const auto& e: l->getElementsView()) {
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

    for (const auto& e: l->getElementsView()) {
        if (e->getType() == ELEMENT_SHAPE) {
            visitShape(layer, dynamic_cast<const Shape*>(e));
        } else if (e->getType() == ELEMENT_STROKE) {
            auto* s = dynamic_cast<const Stroke*>(e);
            auto* stroke = new XmlPointNode(TAG_NAMES[TagType::STROKE]);
            layer->addChild(stroke);
            visitStroke(stroke, s);
        } else if (e->getType() == ELEMENT_TEXT) {
            visitText(layer, dynamic_cast<const Text*>(e));
        } else if (e->getType() == ELEMENT_IMAGE) {
            auto* i = dynamic_cast<const Image*>(e);
            auto* image = new XmlImageNode(TAG_NAMES[TagType::IMAGE]);
            layer->addChild(image);

            if (i->getId() != 0 && this->referencedTargets.contains(i->getId())) {
                char idStr[17];
                snprintf(idStr, sizeof(idStr), "%016" PRIx64, static_cast<uint64_t>(i->getId()));
                image->setAttrib(xoj::xml_attrs::ID_STR, idStr);
            }

            visitImage(image, i);
            if (isMatrixPositiveScaling(*i)) {
                // Save as file version 4 for backward compatibility
                Range r(i->getBoundingBox());
                image->setAttrib(xoj::xml_attrs::LEFT_POS_STR, r.minX);
                image->setAttrib(xoj::xml_attrs::TOP_POS_STR, r.minY);
                image->setAttrib(xoj::xml_attrs::RIGHT_POS_STR, r.maxX);
                image->setAttrib(xoj::xml_attrs::BOTTOM_POS_STR, r.maxY);
                // Add metadata to allow for lazy loading
                const auto& s = i->getNaturalSize();
                image->setAttrib(xoj::xml_attrs::NATURAL_SIZE_STR, std::vector<double>{s.width, s.height});
            } else {
                image->setAttrib(xoj::xml_attrs::MATRIX_STR, makeMatrixVector(*i));
                if (i->hasNaturalSize()) {
                    const auto& s = i->getNaturalSize();
                    image->setAttrib(xoj::xml_attrs::NATURAL_SIZE_STR, std::vector<double>{s.width, s.height});
                }
            }
        } else if (e->getType() == ELEMENT_TEXIMAGE) {
            auto* i = dynamic_cast<const TexImage*>(e);
            auto* image = new XmlTexNode(TAG_NAMES[TagType::TEXIMAGE], std::string(i->getBinaryData()));
            layer->addChild(image);

            if (i->getId() != 0 && this->referencedTargets.contains(i->getId())) {
                char idStr[17];
                snprintf(idStr, sizeof(idStr), "%016" PRIx64, static_cast<uint64_t>(i->getId()));
                image->setAttrib(xoj::xml_attrs::ID_STR, idStr);
            }

            image->setAttrib(xoj::xml_attrs::TEXT_STR, i->getText().c_str());
            Color texColor = i->getColor();
            texColor.alpha = 0xff;
            if (texColor != Colors::black) {
                image->setAttrib(xoj::xml_attrs::COLOR_STR, getColorStr(texColor).c_str());
            }
            if (isMatrixPositiveScaling(*i)) {
                // Save as file version 4 for backward compatibility
                Range r(i->getBoundingBox());
                image->setAttrib(xoj::xml_attrs::LEFT_POS_STR, r.minX);
                image->setAttrib(xoj::xml_attrs::TOP_POS_STR, r.minY);
                image->setAttrib(xoj::xml_attrs::RIGHT_POS_STR, r.maxX);
                image->setAttrib(xoj::xml_attrs::BOTTOM_POS_STR, r.maxY);
                // Add metadata to allow for lazy loading
                const auto& s = i->getNaturalSize();
                image->setAttrib(xoj::xml_attrs::NATURAL_SIZE_STR, std::vector<double>{s.width, s.height});
            } else {
                image->setAttrib(xoj::xml_attrs::MATRIX_STR, makeMatrixVector(*i));
            }
        } else if (e->getType() == ELEMENT_LINK) {
            auto* l = dynamic_cast<const Link*>(e);
            auto* link = new XmlTextNode(TAG_NAMES[TagType::LINK], l->getText());
            layer->addChild(link);

            const XojFont& f = l->getFont();

            link->setAttrib(xoj::xml_attrs::ALIGN_STR, TextAlignment::NAMES[l->getAlignment()]);
            link->setAttrib(xoj::xml_attrs::FONT_STR, f.getName().c_str());
            link->setAttrib(xoj::xml_attrs::SIZE_STR, f.getSize());
            link->setAttrib(xoj::xml_attrs::MATRIX_STR, makeMatrixVector(*l));
            link->setAttrib(xoj::xml_attrs::COLOR_STR, getColorStr(l->getColor()).c_str());
            link->setAttrib(xoj::xml_attrs::URL_STR, l->getUrl().c_str());
        }
    }
}

void SaveHandler::visitPage(XmlNode* root, ConstPageRef p, const Document* doc, int id, const fs::path& target) {
    auto* page = new XmlNode(TAG_NAMES[TagType::PAGE]);
    root->addChild(page);
    page->setAttrib(xoj::xml_attrs::WIDTH_STR, p->getWidth());
    page->setAttrib(xoj::xml_attrs::HEIGHT_STR, p->getHeight());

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

            if (doc->isAttachPdf()) {
                background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::ATTACH]);
                auto filepath = doc->getFilepath();
                Util::clearExtensions(filepath);
                filepath += ".xopp.bg.pdf";
                background->setAttrib(xoj::xml_attrs::FILENAME_STR, "bg.pdf");

                GError* error = nullptr;
                if (!exists(filepath)) {
                    doc->getPdfDocument().save(filepath, &error);
                }

                if (error) {
                    if (!this->errorMessage.empty()) {
                        this->errorMessage += "\n";
                    }
                    this->errorMessage +=
                            FS(_F("Could not write background \"{1}\", {2}") % filepath.u8string() % error->message);

                    g_error_free(error);
                }
            } else {
                // "absolute" just means path. For backward compatibility, it is hard to change the word
                background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::ABSOLUTE]);
                auto normalizedPath = Util::normalizeAssetPath(doc->getPdfFilepath(), target.parent_path(),
                                                               doc->getPathStorageMode());
                background->setAttrib(xoj::xml_attrs::FILENAME_STR, normalizedPath.c_str());
            }
        }
        background->setAttrib(xoj::xml_attrs::PAGE_NUMBER_STR, p->getPdfPageNr() + 1);
    } else if (p->getBackgroundType().isImagePage()) {
        background->setAttrib(xoj::xml_attrs::TYPE_STR, BackgroundType::NAMES[BackgroundType::PIXMAP]);

        int cloneId = p->getBackgroundImage().getCloneId();
        if (cloneId != -1) {
            background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::CLONE]);
            char* filename = g_strdup_printf("%i", cloneId);
            background->setAttrib(xoj::xml_attrs::FILENAME_STR, filename);
            g_free(filename);
        } else if (p->getBackgroundImage().isAttached() && p->getBackgroundImage().getPixbuf()) {
            char* filename = g_strdup_printf("bg_%d.png", this->attachBgId++);
            background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::ATTACH]);
            background->setAttrib(xoj::xml_attrs::FILENAME_STR, filename);

            // Store the changed info to update the document in updateDocumentInfo()
            backgroundImages.emplace_back(ImageInfo{p->getBackgroundImage(), fs::path(filename), id});
            g_free(filename);
        } else {
            // "absolute" just means path. For backward compatibility, it is hard to change the word
            background->setAttrib(xoj::xml_attrs::DOMAIN_STR, Domain::NAMES[Domain::ABSOLUTE]);
            auto normalizedPath = Util::normalizeAssetPath(p->getBackgroundImage().getFilepath(), target.parent_path(),
                                                           doc->getPathStorageMode());
            background->setAttrib(xoj::xml_attrs::FILENAME_STR, normalizedPath.c_str());

            // Store the changed info to update the document in updateDocumentInfo()
            backgroundImages.emplace_back(ImageInfo{p->getBackgroundImage(), std::nullopt, id});
        }
    } else {
        writeSolidBackground(background, p);
    }

    // no layer, but we need to write one layer, else the old Xournal cannot read the file
    if (p->getLayerCount() == 0) {
        auto* layer = new XmlNode(TAG_NAMES[TagType::LAYER]);
        page->addChild(layer);
    }

    for (const Layer* l: p->getLayersView()) {
        visitLayer(page, l);
    }
}

void SaveHandler::writeSolidBackground(XmlNode* background, ConstPageRef p) {
    using xoj::xml_attrs::BackgroundType;
    background->setAttrib(xoj::xml_attrs::TYPE_STR, BackgroundType::NAMES[BackgroundType::SOLID]);
    background->setAttrib(xoj::xml_attrs::COLOR_STR, getColorStr(p->getBackgroundColor()));
    background->setAttrib(xoj::xml_attrs::STYLE_STR,
                          PageTypeHandler::getStringForPageTypeFormat(p->getBackgroundType().format));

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

void SaveHandler::saveTo(const fs::path& filepath, ProgressListener* listener) {
    GzOutputStream out(filepath);

    if (!out.getLastError().empty()) {
        this->errorMessage = out.getLastError();
        return;
    }

    saveTo(&out, filepath, listener);

    out.close();

    if (this->errorMessage.empty()) {
        this->errorMessage = out.getLastError();
    }
}

void SaveHandler::saveTo(OutputStream* out, const fs::path& filepath, ProgressListener* listener) {
    out->write("<?xml version=\"1.0\" standalone=\"no\"?>\n");
    root->writeOut(out, listener);

    for (const auto& info: backgroundImages) {
        if (info.newPath) {
            auto tmpfn = (fs::path(filepath) += ".") += info.newPath.value();
            // Are we certain that does not modify the GdkPixbuf?
            if (!gdk_pixbuf_save(const_cast<GdkPixbuf*>(info.image.getPixbuf()), Util::toGFilename(tmpfn).c_str(),
                                 "png", nullptr, nullptr)) {
                if (!this->errorMessage.empty()) {
                    this->errorMessage += "\n";
                }

                this->errorMessage +=
                        FS(_F("Could not write background \"{1}\". Continuing anyway.") % tmpfn.u8string());
            }
        }
    }
}

void SaveHandler::updateDocumentInfo(Document* doc) {
    for (auto& info: backgroundImages) {
        if (info.newPath) {
            info.image.setFilepath(std::move(info.newPath.value()));
        }
        info.image.setCloneId(info.newId);
    }
    backgroundImages.clear();
}


auto SaveHandler::getErrorMessage() -> const std::string& { return this->errorMessage; }
