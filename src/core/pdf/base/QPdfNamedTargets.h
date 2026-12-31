/*
 * Xournal++
 *
 * The targets of links and bookmarks which a PDF names
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFNameTreeObjectHelper.hh>
#include <qpdf/QPDFObjectHandle.hh>

namespace xoj::pdf {

/// Looks up the targets which a file names, in the catalog's /Dests or in its name tree
class NamedTargets {
public:
    explicit NamedTargets(QPDF& pdf):
            dictionary(pdf.getRoot().getKey("/Dests")),
            tree(pdf.getRoot().getKey("/Names").isDictionary() ? pdf.getRoot().getKey("/Names").getKey("/Dests") :
                                                                 QPDFObjectHandle::newNull()),
            pdf(pdf) {}

    /// The explicit destination (an array) which `target` stands for. Anything else if there is none.
    QPDFObjectHandle resolve(QPDFObjectHandle target) {
        if (target.isName()) {
            target = lookUp(target.getName());
        } else if (target.isString()) {
            const std::string name = target.getUTF8Value();
            QPDFObjectHandle found;
            if (tree.isDictionary() && QPDFNameTreeObjectHelper(tree, pdf).findObject(name, found)) {
                target = found;
            } else {
                target = lookUp("/" + name);
            }
        }
        return target.isDictionary() ? target.getKey("/D") : target;
    }

private:
    QPDFObjectHandle lookUp(const std::string& name) {
        return dictionary.isDictionary() ? dictionary.getKey(name) : QPDFObjectHandle::newNull();
    }

    QPDFObjectHandle dictionary;
    QPDFObjectHandle tree;
    QPDF& pdf;
};

}  // namespace xoj::pdf
