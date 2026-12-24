/*
 * Xournal++
 *
 * Export a document as a .xopp readable by versions without live shapes
 * (file format 6): shapes are flattened to strokes.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "SaveHandler.h"  // for SaveHandler

class XmlNode;
class Shape;

class LegacyXoppExportHandler: public SaveHandler {
public:
    LegacyXoppExportHandler() = default;
    ~LegacyXoppExportHandler() override = default;

protected:
    int fileFormatVersion() const override;
    bool allowZipContainer() const override;
    void visitShape(XmlNode* layer, const Shape* s, const PageNumbers& pages) override;
};
