/*
 * Xournal++
 *
 * Export a document for as .xoj compatible for Xournal,
 * remove all additional features which break the compatibility
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "model/PageRef.h"  // for PageRef

#include "SaveHandler.h"  // for SaveHandler

class AudioContent;
class Image;
class Shape;
class Stroke;
class XmlImageNode;
class XmlNode;
class XmlPointNode;


class XojExportHandler: public SaveHandler {
public:
    XojExportHandler();
    ~XojExportHandler() override;

protected:
    bool allowZipContainer() const override;
    /// Xournal rejects a file with an attribute it does not know
    bool allowElementLinks() const override;
    bool allowExtras() const override;
    void visitPage(XmlNode* root, ConstPageRef p, const Document* doc, int id, const fs::path& target) override;
    void visitImage(XmlImageNode* image, const Image* i) override;
    /// Shapes are not known to Xournal: export them as strokes
    void visitShape(XmlNode* layer, const Shape* s, const PageNumbers& pages) override;

    /**
     * Export the fill attributes
     */
    void visitStrokeExtended(XmlPointNode* stroke, const Stroke* s) override;
    void writeHeader() override;
    void writeSolidBackground(XmlNode* background, ConstPageRef p) override;
    void writeAudio(XmlNode* node, const AudioContent& audio) override;
    void writeBackgroundName(XmlNode* background, ConstPageRef p) override;

private:
    /// The page being visited, for messages
    size_t pageNumber = 0;
};
