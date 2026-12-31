/*
 * Xournal++
 *
 * Flags for background painting
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

namespace xoj::view {
class PdfPart;

/// Whoever shows the PDF has rendered it before, see xoj::drawWithPdf(): drawing never waits for the PDF library
class PDFBackgroundTreatment {
public:
    static constexpr PDFBackgroundTreatment hide() { return PDFBackgroundTreatment(nullptr); }
    /// @param rendered is used when the page is drawn, and may be filled until then
    static constexpr PDFBackgroundTreatment show(const PdfPart& rendered) { return PDFBackgroundTreatment(&rendered); }
    static PDFBackgroundTreatment show(const PdfPart&& temporary) = delete;

    /// Null if the PDF is hidden
    constexpr const PdfPart* getPart() const { return part; }

private:
    constexpr explicit PDFBackgroundTreatment(const PdfPart* part): part(part) {}
    const PdfPart* part;
};
static constexpr PDFBackgroundTreatment HIDE_PDF_BACKGROUND = PDFBackgroundTreatment::hide();

enum ImageBackgroundTreatment : bool { SHOW_IMAGE_BACKGROUND = true, HIDE_IMAGE_BACKGROUND = false };
enum RulingBackgroundTreatment : bool { SHOW_RULING_BACKGROUND = true, HIDE_RULING_BACKGROUND = false };
enum BackgroundColorTreatment : bool { FORCE_AT_LEAST_BACKGROUND_COLOR = true, DONT_FORCE_BACKGROUND_COLOR = false };
enum VisibilityTreatment : bool { FORCE_VISIBLE = true, USE_DOCUMENT_VISIBILITY = false };
/// What is seen of a hidden background: the checkerboard of the editor, or nothing, as in an export and a print
enum HiddenBackgroundTreatment : bool { HIDDEN_IS_CHECKERBOARD = true, HIDDEN_IS_NOTHING = false };

struct BackgroundFlags {
    PDFBackgroundTreatment showPDF;
    ImageBackgroundTreatment showImage;
    RulingBackgroundTreatment showRuling;
    BackgroundColorTreatment forceBackgroundColor = DONT_FORCE_BACKGROUND_COLOR;
    VisibilityTreatment forceVisible = USE_DOCUMENT_VISIBILITY;
    HiddenBackgroundTreatment hidden = HIDDEN_IS_CHECKERBOARD;
};

/// For an export and a print. Of a page of a PDF nothing is drawn (its own renderer did that before), and a hidden
/// background is nothing
static constexpr BackgroundFlags BACKGROUND_WITHOUT_PDF = {HIDE_PDF_BACKGROUND,     SHOW_IMAGE_BACKGROUND,
                                                           SHOW_RULING_BACKGROUND,  DONT_FORCE_BACKGROUND_COLOR,
                                                           USE_DOCUMENT_VISIBILITY, HIDDEN_IS_NOTHING};

constexpr BackgroundFlags backgroundWithPdf(const PdfPart& rendered,
                                            VisibilityTreatment visibility = USE_DOCUMENT_VISIBILITY) {
    return {PDFBackgroundTreatment::show(rendered), SHOW_IMAGE_BACKGROUND, SHOW_RULING_BACKGROUND,
            DONT_FORCE_BACKGROUND_COLOR, visibility};
}
BackgroundFlags backgroundWithPdf(const PdfPart&& temporary, VisibilityTreatment = USE_DOCUMENT_VISIBILITY) = delete;

static constexpr BackgroundFlags BACKGROUND_FORCE_PAINT_BACKGROUND_COLOR_ONLY = {
        HIDE_PDF_BACKGROUND, HIDE_IMAGE_BACKGROUND, HIDE_RULING_BACKGROUND, FORCE_AT_LEAST_BACKGROUND_COLOR,
        FORCE_VISIBLE};
}  // namespace xoj::view
