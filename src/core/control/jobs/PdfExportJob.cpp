#include "PdfExportJob.h"

#include <memory>   // for unique_ptr, allocator
#include <string>   // for string
#include <utility>  // for move

#include "control/Control.h"               // for Control
#include "control/jobs/BaseExportJob.h"    // for BaseExportJob
#include "control/jobs/XournalScheduler.h"  // for XournalScheduler
#include "model/Document.h"                // for Document
#include "pdf/base/XojPdfExport.h"         // for XojPdfExport
#include "pdf/base/XojPdfExportFactory.h"  // for XojPdfExportFactory
#include "util/PathUtil.h"                 // for clearExtensions
#include "util/i18n.h"                     // for _

PdfExportJob::PdfExportJob(Control* control, fs::path filepath):
        PdfExportJob(control, control->handToOutput(), std::move(filepath)) {}

PdfExportJob::PdfExportJob(Control* control, OutputSource source, fs::path filepath):
        BaseExportJob(control, _("PDF Export"), std::move(source)) {
    this->filepath = std::move(filepath);
}

void PdfExportJob::start(Control* control, fs::path filepath) {
    OutputSource source = control->handToOutput();
    const Document& doc = *source.document();  // Stays where it is when the source is moved
    askBeforeExport(control, doc, {filepath}, filepath, [control, source = std::move(source), filepath]() mutable {
        auto* job = new PdfExportJob(control, std::move(source), std::move(filepath));
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
    });
}

PdfExportJob::~PdfExportJob() = default;

void PdfExportJob::run() {
    Document* doc = this->source.document();

    doc->lock_shared();
    std::unique_ptr<XojPdfExport> pdfe = XojPdfExportFactory::createExport(this->source, control);
    doc->unlock_shared();

    if (testExportTarget(doc, this->filepath, this->errorMsg) && !pdfe->createPdf(this->filepath, false)) {
        // The path is valid but the export failed...
        this->errorMsg = pdfe->getLastError();
    }
    if (control->getWindow()) {
        // Will show putative error message
        callAfterRun();
    }
}
