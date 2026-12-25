/*
 * Xournal++
 *
 * Image export implementation
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <string>   // for string
#include <utility>  // for pair
#include <vector>   // for vector

#include <cairo.h>  // for cairo_surface_t, cairo_t

#include "control/jobs/ExportParameters.h"
#include "util/ElementRange.h"  // for PageRangeVector, LayerRangeVector

#include "BaseExportJob.h"  // for ExportBackgroundType, EXPORT_BACKGROUND_ALL
#include "filesystem.h"     // for path

class Document;
class OutputSource;
class ProgressListener;
class DocumentView;

namespace xoj::exporting {
class PageImageExportFormat;
}

/**
 * @brief A class handling export as images
 */
class ImageExport {
public:
    ImageExport(const OutputSource& source, fs::path file, const xoj::exporting::PageImageExportFormat& format,
                ExportBackgroundType exportBackground, const PageRangeVector& exportRange);
    virtual ~ImageExport();

public:
    /**
     * @brief Get the last error message
     * @return The last error message to show to the user
     */
    std::string getLastErrorMsg() const;

    /**
     * @brief Create one Graphics file per page
     * @param stateListener A listener to track the progress
     */
    void exportGraphics(ProgressListener* stateListener);

    /// The files exportGraphics() writes
    std::vector<fs::path> getOutputFiles() const;

    /**
     * @brief Set a quality level for PNG exports
     * @param qParam A quality parameter for the export
     */
    void setQualityParameter(RasterImageQualityParameter qParam);

    /**
     * @brief Set a quality level for PNG exports
     * @param criterion A quality criterion for the export
     * @param value The target value of this criterion
     */
    void setQualityParameter(ExportQualityCriterion criterion, int value);

    /**
     * @brief Select layers to export by parsing str
     * @param str A string parsed to get a list of layers
     */
    void setLayerRange(const char* str);

private:
    /// The pages to export: the index of each, and the number for the name of its file
    std::vector<std::pair<size_t, size_t>> getPagesToExport() const;

    /**
     * @brief Create Cairo surface for a given page
     * @param width the width of the page being exported
     * @param height the height of the page being exported
     * @param output where the image is written
     */
    void createSurface(double width, double height, const fs::path& output);

    /**
     * Free / store the surface
     */
    bool freeSurface(const fs::path& output);

    /**
     * @brief Get a filename with a (page) number appended
     * @param no The appended number. If no==-1, does not append anything.
     * e.g. .../export-2.png, if the no is -1, return .../export.png
     *
     * @return The filename
     */
    fs::path getFilenameWithNumber(size_t no) const;

    /**
     * @brief Export a single PNG/SVG page
     * @param pageId The index of the page being exported
     * @param output Where the image is written
     * @param view A DocumentView for drawing the page
     */
    enum class PageResult { WRITTEN, MISSING, NOT_WRITTEN };
    PageResult exportImagePage(size_t pageId, const fs::path& output, DocumentView& view);

    static constexpr size_t SINGLE_PAGE = size_t(-1);

public:
    /**
     * Document to export
     */
    Document* doc = nullptr;

    /**
     * Filename for export
     */
    fs::path file;

    /**
     * What is written for each page
     */
    const xoj::exporting::PageImageExportFormat& imageFormat;

    /**
     * Do not export the Background
     */
    ExportBackgroundType exportBackground = EXPORT_BACKGROUND_ALL;

    /**
     * The range to export
     */
    const PageRangeVector exportRange;

    /**
     * @brief A pointer to a range of layers to export (the same for every exported pages)
     */
    std::unique_ptr<LayerRangeVector> layerRange;

    /**
     * @brief The export quality parameters, used by raster formats
     */
    RasterImageQualityParameter qualityParameter = RasterImageQualityParameter();

    /**
     * Export surface
     */
    cairo_surface_t* surface = nullptr;

    /**
     * Cairo context
     */
    cairo_t* cr = nullptr;

    /**
     * The last error message to show to the user
     */
    std::string lastError;
};
