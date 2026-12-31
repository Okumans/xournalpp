/*
 * Xournal++
 *
 * PDF Document Export Abstraction Interface - uses cairo for the annotations and overlay them on the original PDF using
 * another PDF library
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */
#pragma once

#include <cstddef>  // for size_t
#include <sstream>
#include <vector>  // for vector

#include "util/ElementRange.h"  // for PageRangeVector

#include "PdfLinks.h"           // for PdfLink
#include "XojCairoPdfExport.h"  // for XojPdfExport
#include "filesystem.h"         // for path

class Document;
class ProgressListener;

class HybridPdfExport: public XojCairoPdfExport {
public:
    HybridPdfExport(const Document* doc, ProgressListener* progressListener);
    ~HybridPdfExport() override;

public:

    struct OutputPageInfo {
        bool hasOverlay;
        size_t pdfBackgroundPageNumber;
        double height = 0;                          ///< of the page of the notebook
        std::vector<xoj::pdf::PdfLink> links = {};  ///< the page numbers are those of the output
        bool hiddenBackground = false;              ///< the PDF page stays in its place, but shows nothing of its own
    };
    /// Occurrences of a given background page
    struct Occurrences {
        size_t number = 0;
        bool hasOverlay = false;
    };
    // Count occurrences of background pages: the user might have duplicated or removed pages
    static std::vector<Occurrences> countOccurrences(size_t backgroundPageCount,
                                                     const std::vector<OutputPageInfo>& outputPageInfos);

protected:
    bool writePdf(fs::path const& file, bool progressiveMode) override;
    bool writePdf(fs::path const& file, const PageRangeVector& range, bool progressiveMode) override;
    bool startPdf(std::stringstream& stream);
    virtual bool overlayAndSave(const fs::path& saveDestination, std::stringstream& overlaystream,
                                const std::vector<OutputPageInfo>& outputPageInfos) = 0;
    static std::string createPDFDateStringForNow();  // See PDF 1.7 specs - section 7.9.4
};
