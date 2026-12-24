/*
 * Xournal++
 *
 * Takes back and repeats an edit of the PDF of a document, byte by byte
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional
#include <string>    // for string

#include "pdf/base/PdfDocumentEditor.h"  // for PdfBytes
#include "util/BytesDelta.h"             // for BytesDelta

#include "filesystem.h"  // for path

class Document;

/**
 * Every edit of the PDF needs one, whatever else it does. Page numbers are only valid for the bytes they were made for:
 * an edit that left the PDF as it is upon undo would make the edits before it impossible to take back.
 *
 * It does not keep the PDFs, but how they differ.
 */
class PdfEditRecord {
public:
    /// Nothing was edited: undo and redo do nothing
    PdfEditRecord() = default;

    /**
     * Gives the document an edited PDF, embedded, under the path of the old one.
     * The caller holds the document lock.
     * @return nullopt upon failure, with the document as it was and errorMessage set
     */
    static std::optional<PdfEditRecord> perform(Document& doc, const xoj::pdf::PdfBytes& edited,
                                                std::string& errorMessage);

    /// The caller holds the document lock. The pages of the document still have the page numbers of the other PDF.
    bool undo(Document& doc, std::string& errorMessage) const;
    bool redo(Document& doc, std::string& errorMessage) const;

private:
    struct Origin {
        fs::path filepath;
        bool attached = false;
        bool empty = false;  ///< There was no PDF
    };
    static bool restore(Document& doc, const xoj::util::BytesDelta& delta, const Origin& origin,
                        std::string& errorMessage);

    bool edited = false;
    Origin before;
    Origin after;
    xoj::util::BytesDelta toBefore;
    xoj::util::BytesDelta toAfter;
};
