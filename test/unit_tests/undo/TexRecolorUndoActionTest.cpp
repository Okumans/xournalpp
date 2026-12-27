/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Unit tests for TexRecolorUndoAction and <teximage color="..."> XML persistence
 *
 * @license GNU GPLv2 or later
 */

#include <memory>   // for make_shared, make_unique, unique_ptr
#include <string>   // for string
#include <utility>  // for move
#include <vector>   // for vector

#include <config-test.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/GladeSearchpath.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/PageRef.h"
#include "model/TexImage.h"
#include "model/XojPage.h"
#include "undo/TexRecolorUndoAction.h"
#include "util/Color.h"
#include "util/Matrix.h"
#include "util/OutputStream.h"
#include "util/PathUtil.h"
#include "util/raii/CairoWrappers.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {
std::unique_ptr<Control> makeHeadlessControl() {
    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
    return std::make_unique<Control>(nullptr, &paths);
}

std::string makeSolidPngBytes(int w, int h, unsigned char r, unsigned char g, unsigned char b) {
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
    cairo_t* cr = cairo_create(surface.get());
    cairo_set_source_rgba(cr, r / 255.0, g / 255.0, b / 255.0, 1.0);
    cairo_paint(cr);
    cairo_destroy(cr);

    std::string out;
    cairo_surface_write_to_png_stream(
            surface.get(),
            [](void* closure, const unsigned char* data, unsigned int length) -> cairo_status_t {
                static_cast<std::string*>(closure)->append(reinterpret_cast<const char*>(data), length);
                return CAIRO_STATUS_SUCCESS;
            },
            &out);
    return out;
}
}  // namespace

TEST(TexRecolorUndoActionTest, DefaultColorIsOpaqueBlack) {
    TexImage tex;
    EXPECT_EQ(tex.getColor(), Colors::black);
    EXPECT_EQ(tex.getColor().alpha, 0xff);
}

TEST(TexRecolorUndoActionTest, UndoRedoSwapsBytesAndColorAndPreservesTransform) {
    auto control = makeHeadlessControl();
    auto page = std::make_shared<XojPage>(595.0, 842.0);
    auto* layer = page->getSelectedLayer();

    const std::string oldBytesA = makeSolidPngBytes(20, 10, 0, 0, 0);
    const std::string newBytesA = makeSolidPngBytes(20, 10, 255, 0, 0);
    const std::string oldBytesB = makeSolidPngBytes(16, 12, 0, 0, 255);
    const std::string newBytesB = makeSolidPngBytes(16, 12, 0, 180, 0);

    const xoj::util::Matrix matA{1.5, 0.25, -0.1, 2.0, {30.0, 40.0}};
    const xoj::util::Matrix matB{0.8, 0.0, 0.0, 0.9, {120.0, 200.0}};

    auto elemA = std::make_unique<TexImage>();
    elemA->setText("x^2");
    ASSERT_TRUE(elemA->loadData(std::string(newBytesA)));
    elemA->setColor(Color(0xffff0000U));
    elemA->setTransformation(matA);
    TexImage* a = elemA.get();

    auto elemB = std::make_unique<TexImage>();
    elemB->setText("y^3");
    ASSERT_TRUE(elemB->loadData(std::string(newBytesB)));
    elemB->setColor(Color(0xff00b400U));
    elemB->setTransformation(matB);
    TexImage* b = elemB.get();

    layer->addElement(xoj::test::writeTo(*layer), std::move(elemA));
    layer->addElement(xoj::test::writeTo(*layer), std::move(elemB));

    std::vector<TexRecolorUndoAction::Entry> entries;
    entries.push_back({a, oldBytesA, Colors::black, newBytesA, Color(0xffff0000U)});
    entries.push_back({b, oldBytesB, Color(0xff0000ffU), newBytesB, Color(0xff00b400U)});

    TexRecolorUndoAction action(page, std::move(entries));
    EXPECT_EQ(action.getPages().size(), 1U);
    EXPECT_EQ(action.getPages()[0], page);
    EXPECT_FALSE(action.getText().empty());

    ASSERT_TRUE(action.undo(control.get()));
    EXPECT_EQ(a->getBinaryData(), oldBytesA);
    EXPECT_EQ(a->getColor(), Colors::black);
    EXPECT_EQ(a->getTransformation(), matA);
    EXPECT_EQ(b->getBinaryData(), oldBytesB);
    EXPECT_EQ(b->getColor(), Color(0xff0000ffU));
    EXPECT_EQ(b->getTransformation(), matB);

    ASSERT_TRUE(action.redo(control.get()));
    EXPECT_EQ(a->getBinaryData(), newBytesA);
    EXPECT_EQ(a->getColor(), Color(0xffff0000U));
    EXPECT_EQ(a->getTransformation(), matA);
    EXPECT_EQ(b->getBinaryData(), newBytesB);
    EXPECT_EQ(b->getColor(), Color(0xff00b400U));
    EXPECT_EQ(b->getTransformation(), matB);

    // Undo a second time to verify snapshots remain valid.
    ASSERT_TRUE(action.undo(control.get()));
    EXPECT_EQ(a->getBinaryData(), oldBytesA);
    EXPECT_EQ(a->getColor(), Colors::black);
    EXPECT_EQ(a->getTransformation(), matA);
}

TEST(TexImageColorXmlTest, SaveAndReloadRoundTripAndDefaultBlack) {
    Document doc(nullptr);
    auto page = std::make_shared<XojPage>(595.0, 842.0);
    auto* layer = page->getSelectedLayer();

    const std::string png = makeSolidPngBytes(12, 8, 10, 20, 30);

    auto colored = std::make_unique<TexImage>();
    colored->setText("E=mc^2");
    ASSERT_TRUE(colored->loadData(std::string(png)));
    colored->setColor(Color(0xff3366ccU));
    colored->setTransformation(xoj::util::Matrix{1.2, 0.1, 0.0, 1.4, {10.0, 20.0}});
    layer->addElement(xoj::test::writeTo(*layer), std::move(colored));

    auto black = std::make_unique<TexImage>();
    black->setText("a+b");
    ASSERT_TRUE(black->loadData(std::string(png)));
    black->setColor(Colors::black);
    black->setTransformation(xoj::util::Matrix{1.0, 0.0, 0.0, 1.0, {50.0, 60.0}});
    layer->addElement(xoj::test::writeTo(*layer), std::move(black));

    doc.addPage(xoj::test::writeTo(doc), page);

    const fs::path tmpPath = fs::temp_directory_path() / "xournalpp-test-units_TexImageColorRoundTrip.xopp";
    SaveHandler saver;
    saver.prepareSave(&doc, tmpPath);
    saver.saveTo(tmpPath);

    LoadHandler loader;
    auto reloaded = loader.loadDocument(tmpPath);
    std::error_code ec;
    fs::remove(tmpPath, ec);

    ASSERT_NE(reloaded, nullptr);
    ASSERT_EQ(reloaded->getPageCount(), 1U);
    const auto* rLayer = reloaded->getPage(0)->getLayersView().front();
    ASSERT_EQ(rLayer->getElementsView().size(), 2U);

    const auto* rColored = dynamic_cast<const TexImage*>(rLayer->getElementsView()[0]);
    const auto* rBlack = dynamic_cast<const TexImage*>(rLayer->getElementsView()[1]);
    ASSERT_NE(rColored, nullptr);
    ASSERT_NE(rBlack, nullptr);
    EXPECT_EQ(rColored->getColor(), Color(0xff3366ccU));
    EXPECT_EQ(rBlack->getColor(), Colors::black);
}

TEST(TexImageColorXmlTest, LegacyV4WithoutColorLoadsAsBlack) {
    LoadHandler loader;
    auto doc = loader.loadDocument(GET_TESTFILE(u8"load/latex-fileversion-4.xopp"));
    ASSERT_NE(doc, nullptr);
    const auto* layer = doc->getPage(0)->getLayersView().front();
    ASSERT_EQ(layer->getElementsView().size(), 1U);
    const auto* tex = dynamic_cast<const TexImage*>(layer->getElementsView()[0]);
    ASSERT_NE(tex, nullptr);
    EXPECT_EQ(tex->getColor(), Colors::black);
}
