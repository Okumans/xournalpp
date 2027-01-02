/*
 * Xournal++
 *
 * Makes a notebook of a page template
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "ImportFormat.h"

class DocumentReplacer;

namespace xoj::importing {

class TemplateImport final: public ImportFormat {
public:
    explicit TemplateImport(const DocumentReplacer& documents): documents(&documents) {}

    std::string getId() const override { return "xopt"; }
    std::string getName() const override;
    std::vector<std::string> getExtensions() const override { return {"xopt"}; }
    std::vector<ImportFileType> getFileTypes() const override;
    void start(const fs::path& file, ImportDone done) override;

private:
    const DocumentReplacer* documents;
};

}  // namespace xoj::importing
