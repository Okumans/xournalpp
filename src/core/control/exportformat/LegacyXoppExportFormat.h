/*
 * Xournal++
 *
 * Export to the .xopp format of older versions of Xournal++
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "XmlExportFormat.h"

namespace xoj::exporting {

class LegacyXoppExportFormat: public XmlExportFormat {
public:
    const char* getId() const override { return "xopp-legacy"; }
    const char* getName() const override;
    const xoj::FileType& getFileType() const override;

protected:
    std::unique_ptr<SaveHandler> makeHandler() const override;
};

}  // namespace xoj::exporting
