/*
 * Xournal++
 *
 * Writes small PDFs for tests, object by object
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "pdf/base/PdfDocumentEditor.h"  // for PdfBytes

namespace xoj::test {

/// A stream object with these operators
inline std::string pdfStream(const std::string& data) {
    return "<< /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream";
}

/// @param objects the bodies of objects 1, 2, ...; object 1 is the catalog
inline xoj::pdf::PdfBytes pdfFromObjects(const std::vector<std::string>& objects) {
    auto pdf = std::make_shared<std::string>("%PDF-1.7\n");
    std::vector<size_t> offsets;
    for (size_t i = 0; i < objects.size(); ++i) {
        offsets.push_back(pdf->size());
        *pdf += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const size_t xref = pdf->size();
    const std::string size = std::to_string(objects.size() + 1);
    *pdf += "xref\n0 " + size + "\n0000000000 65535 f \n";
    for (size_t offset: offsets) {
        const std::string digits = std::to_string(offset);
        *pdf += std::string(10 - digits.size(), '0') + digits + " 00000 n \n";
    }
    *pdf += "trailer\n<< /Size " + size + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return pdf;
}

}  // namespace xoj::test
