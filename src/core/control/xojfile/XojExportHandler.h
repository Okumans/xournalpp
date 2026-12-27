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

class XmlNode;


class XojExportHandler: public SaveHandler {
public:
    XojExportHandler();
    ~XojExportHandler() override;

protected:
    bool allowZipContainer() const override;
    xoj::xojfile::FileTarget fileTarget() const override;

    void writeHeader() override;
    void writeSolidBackground(XmlNode* background, ConstPageRef p) override;
    void writeBackgroundName(XmlNode* background, ConstPageRef p) override;
};
