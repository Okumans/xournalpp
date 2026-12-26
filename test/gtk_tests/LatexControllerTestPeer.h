/*
 * Xournal++
 *
 * What the LaTeX dialog does when it is accepted, without running LaTeX
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <string>

#include <cairo-pdf.h>
#include <glib.h>

#include "control/Control.h"
#include "control/LatexController.h"
#include "model/TexImage.h"

struct LatexControllerTestPeer {
    /// An existing formula, or a text which becomes one, is changed and accepted
    static void replace(Control* control, const PageRef& page, const Element* original) {
        LatexController latex(control);
        latex.page = page;
        latex.selectedElem = dynamic_cast<const RectangularElement*>(original);
        latex.temporaryRender = std::make_unique<TexImage>();
        latex.isValidTex = true;
        latex.insertTexImage();
    }

    /// A new formula, 60 by 24, at the given place
    static void insert(Control* control, const PageRef& page, double x, double y) {
        static std::string pdf;
        if (pdf.empty()) {
            cairo_surface_t* surface = cairo_pdf_surface_create_for_stream(
                    +[](void* out, const unsigned char* data, unsigned int length) {
                        static_cast<std::string*>(out)->append(reinterpret_cast<const char*>(data), length);
                        return CAIRO_STATUS_SUCCESS;
                    },
                    &pdf, 60, 24);
            cairo_t* cr = cairo_create(surface);
            cairo_rectangle(cr, 2, 2, 50, 20);
            cairo_fill(cr);
            cairo_destroy(cr);
            cairo_surface_destroy(surface);
        }
        LatexController latex(control);
        latex.page = page;
        latex.posx = x;
        latex.posy = y;
        latex.selectedElem = nullptr;
        latex.temporaryRender = std::make_unique<TexImage>();
        GError* error = nullptr;
        latex.temporaryRender->loadData(std::string(pdf), &error);
        g_clear_error(&error);
        latex.temporaryRender->move(x, y);
        latex.isValidTex = true;
        latex.insertTexImage();
    }
};
