/*
 * Xournal++
 *
 * Makes a notebook of a picture, which becomes the background of its page
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "ImportFormat.h"

class DocumentReplacer;

namespace xoj::importing {

class PictureImport final: public ImportFormat {
public:
    explicit PictureImport(const DocumentReplacer& documents): documents(&documents) {}

    std::string getId() const override { return "png"; }
    std::string getName() const override;
    std::vector<std::string> getExtensions() const override { return {"png"}; }
    /// None: a folder of notebooks would be full of pictures
    std::vector<ImportFileType> getFileTypes() const override { return {}; }
    bool isPutOnThePageByADrop() const override { return true; }
    void start(const fs::path& file, ImportDone done) override;

private:
    const DocumentReplacer* documents;
};

}  // namespace xoj::importing
