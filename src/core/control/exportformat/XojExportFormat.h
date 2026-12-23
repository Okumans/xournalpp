/*
 * Xournal++
 *
 * Export to the format of Xournal
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "XmlExportFormat.h"

namespace xoj::exporting {

class XojExportFormat: public XmlExportFormat {
public:
    const char* getId() const override { return "xoj"; }
    const char* getName() const override { return "XOJ"; }
    const xoj::FileType& getFileType() const override;

protected:
    std::unique_ptr<SaveHandler> makeHandler() const override;
};

}  // namespace xoj::exporting
