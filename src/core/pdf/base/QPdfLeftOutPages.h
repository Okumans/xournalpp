/*
 * Xournal++
 *
 * What a PDF must not take along of pages which are left out of it. Only with QPDF support.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <vector>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>

namespace xoj::pdf {

/**
 * To be called for every PDF which is written without pages of another one, or with pages which shall show nothing.
 * Taking a page out of the page tree is not enough: whatever still refers to it would take its content into the file,
 * as would a form field its value and the structure tree its text.
 *
 * The removed pages become null: links, named targets and the like which lead to them lose their target. Their
 * annotations, the form fields and structure elements which only they had, and the images which only they showed, go.
 * What belongs to the document as a whole (attached files, layers, fonts) stays.
 *
 * @param kept the pages of the output which show what they did
 * @param removed pages which the output does not have (they may still be in the page tree)
 * @param blanked pages of the output which keep their place and size, but show nothing
 */
void leaveOutPages(QPDF& pdf, std::vector<QPDFObjectHandle> kept, std::vector<QPDFObjectHandle> removed,
                   std::vector<QPDFObjectHandle> blanked = {});

}  // namespace xoj::pdf
