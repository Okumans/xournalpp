#include <algorithm>  // for next_permutation
#include <array>      // for array
#include <cmath>      // for abs
#include <cstddef>    // for size_t
#include <memory>     // for make_unique, make_shared, unique_ptr
#include <string>     // for string
#include <vector>     // for vector

#include <config-test.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/stylebar/StyleBarModel.h"
#include "control/tools/BindingFollower.h"
#include "control/tools/EditSelectionContents.h"
#include "control/tools/SelectionTransform.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/GladeSearchpath.h"
#include "model/Document.h"
#include "model/ElementInsertionPosition.h"
#include "model/Font.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/PageRef.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "model/XojPage.h"
#include "undo/DeleteUndoAction.h"
#include "undo/GroupUndoAction.h"
#include "undo/MoveUndoAction.h"
#include "undo/RotateUndoAction.h"
#include "undo/ScaleUndoAction.h"
#include "undo/ShapeBindingUndoAction.h"
#include "undo/ShapeLabelUndoAction.h"
#include "undo/ShapeStyleUndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "util/OutputStream.h"
#include "util/Point.h"
#include "util/Rectangle.h"
#include "util/raii/CairoWrappers.h"

#include "filesystem.h"

namespace {

using P = xoj::util::Point<double>;
using xoj::util::Rectangle;

class StringOutputStream final: public OutputStream {
public:
    void write(const char* buf, size_t len) override { data.append(buf, len); }
    void close() override {}
    std::string data;
};

struct Fixture {
    GladeSearchpath paths;
    std::unique_ptr<Control> control;
    PageRef page;
    Layer* layer = nullptr;
    Shape* boxA = nullptr;
    Shape* boxB = nullptr;
    Shape* arrow = nullptr;

    Fixture() {
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        control = std::make_unique<Control>(nullptr, &paths);
        page = std::make_shared<XojPage>(600.0, 600.0);
        control->getDocument()->addPage(page);
        layer = page->getSelectedLayer();

        ShapeStyle boxStyle;
        boxStyle.corners = ShapeCorners::Sharp;
        boxStyle.width = 2.0;

        auto a = Shape::makeClosed(ShapeKind::Rectangle, {{120, 200}, 80, 60, 0.0}, Color(0x000000U), boxStyle);
        a->setId(101);
        boxA = a.get();
        layer->addElement(std::move(a));

        auto b = Shape::makeClosed(ShapeKind::Rectangle, {{360, 200}, 80, 60, 0.0}, Color(0x000000U), boxStyle);
        b->setId(102);
        boxB = b.get();
        layer->addElement(std::move(b));

        ShapeStyle arrowStyle;
        arrowStyle.width = 2.0;
        auto arr = Shape::makeLinear(ShapeKind::Arrow, {P{160, 200}, P{320, 200}}, Color(0x000000U), arrowStyle);
        arr->setId(201);
        arr->setBinding(ShapeEnd::Start, {boxA->getId()});
        arr->setBinding(ShapeEnd::End, {boxB->getId()});
        arrow = arr.get();
        layer->addElement(std::move(arr));

        xoj::shape::rerouteBindings(*layer, xoj::shape::LayerBindingTargets(*layer));
    }

    void expectArrowBoundExact(const char* ctx) const {
        const P wantStart = xoj::shape::boundPoint(*boxA, boxB->getFrame().centre, {1, 0});
        const P wantEnd = xoj::shape::boundPoint(*boxB, boxA->getFrame().centre, {-1, 0});
        const auto& pts = arrow->getPoints();
        ASSERT_EQ(pts.size(), 2u) << ctx;
        EXPECT_NEAR(pts[0].x, wantStart.x, 0.01) << ctx;
        EXPECT_NEAR(pts[0].y, wantStart.y, 0.01) << ctx;
        EXPECT_NEAR(pts[1].x, wantEnd.x, 0.01) << ctx;
        EXPECT_NEAR(pts[1].y, wantEnd.y, 0.01) << ctx;
    }

    enum class Op { MoveB, ScaleB, RotateB, LabelGrowB, WidthB };

    void applyOp(Op op) {
        UndoRedoHandler* undo = control->getUndoRedoHandler();
        switch (op) {
            case Op::MoveB: {
                std::vector<Element*> elts{boxB};
                boxB->move(25.0, -30.0);
                undo->addUndoAction(std::make_unique<MoveUndoAction>(layer, page, elts, 25.0, -30.0, layer, page));
                break;
            }
            case Op::ScaleB: {
                const P c = boxB->getFrame().centre;
                std::vector<Element*> elts{boxB};
                boxB->scale(c.x, c.y, 1.35, 1.2, 0.0, false);
                undo->addUndoAction(std::make_unique<ScaleUndoAction>(page, &elts, c.x, c.y, 1.35, 1.2, 0.0, false));
                break;
            }
            case Op::RotateB: {
                const P c = boxB->getFrame().centre;
                std::vector<Element*> elts{boxB};
                boxB->rotate(c.x, c.y, 0.45);
                undo->addUndoAction(std::make_unique<RotateUndoAction>(page, &elts, c.x, c.y, 0.45));
                break;
            }
            case Op::LabelGrowB: {
                auto before = boxB->getLabel() ? boxB->getLabel()->cloneText() : nullptr;
                const auto beforeGeo = boxB->getGeometry();
                auto txt = std::make_unique<Text>();
                txt->setFont(XojFont("Sans", 12));
                txt->setAlignment(TextAlignment::CENTER);
                txt->setText("line one two three four five six seven eight nine ten eleven twelve");
                boxB->setLabel(std::move(txt));
                auto after = boxB->getLabel() ? boxB->getLabel()->cloneText() : nullptr;
                undo->addUndoAction(std::make_unique<ShapeLabelUndoAction>(page, boxB, std::move(before), beforeGeo,
                                                                           std::move(after), boxB->getGeometry()));
                break;
            }
            case Op::WidthB: {
                xoj::stylebar::ShapeLook before{boxB->getColor(), boxB->getStyle()};
                xoj::stylebar::ShapeLook after = before;
                after.style.width = before.style.width + 6.0;
                boxB->setStyle(after.style);
                auto act = std::make_unique<ShapeStyleUndoAction>(page, layer);
                act->add(boxB, std::move(before), std::move(after));
                undo->addUndoAction(std::move(act));
                break;
            }
        }
    }
};

}  // namespace

TEST(BindingFollow, UndoRedoEverySequence) {
    const std::array<Fixture::Op, 5> allOps{Fixture::Op::MoveB, Fixture::Op::ScaleB, Fixture::Op::RotateB,
                                            Fixture::Op::LabelGrowB, Fixture::Op::WidthB};
    // Test sequences of length 4 covering every combination of distinct operations (5*4*3*2 = 120 permutations
    // restricted to 4 steps each, plus undo/redo sweeps at every depth).
    std::array<int, 5> idx{0, 1, 2, 3, 4};
    int tested = 0;
    do {
        Fixture f;
        f.expectArrowBoundExact("initial");
        UndoRedoHandler* undo = f.control->getUndoRedoHandler();

        for (int step = 0; step < 4; ++step) {
            f.applyOp(allOps[idx[step]]);
            f.expectArrowBoundExact("after apply");
        }
        // Undo all 4 steps
        for (int step = 3; step >= 0; --step) {
            undo->undo();
            f.expectArrowBoundExact("after undo");
        }
        // Redo all 4 steps
        for (int step = 0; step < 4; ++step) {
            undo->redo();
            f.expectArrowBoundExact("after redo");
        }
        // Undo 2, redo 1, undo 3, redo 3
        undo->undo();
        f.expectArrowBoundExact("mid undo 1");
        undo->undo();
        f.expectArrowBoundExact("mid undo 2");
        undo->redo();
        f.expectArrowBoundExact("mid redo 1");
        undo->undo();
        f.expectArrowBoundExact("mid undo 3");
        undo->undo();
        f.expectArrowBoundExact("mid undo 4");
        undo->undo();
        f.expectArrowBoundExact("mid undo 5");
        for (int k = 0; k < 4; ++k) {
            undo->redo();
            f.expectArrowBoundExact("final redo");
        }
        ++tested;
    } while (std::next_permutation(idx.begin(), idx.end()));
    EXPECT_EQ(tested, 120);
}

TEST(BindingFollow, BodyMoveUnbindsOneUndo) {
    Fixture f;
    const auto origPts = f.arrow->getPoints();
    ASSERT_EQ(f.arrow->getBinding(ShapeEnd::Start).target, f.boxA->getId());
    ASSERT_EQ(f.arrow->getBinding(ShapeEnd::End).target, f.boxB->getId());

    const Rectangle<double> origBounds(f.arrow->getBoundingBox());
    EditSelectionContents contents(origBounds, origBounds, f.page, f.layer, nullptr);
    auto [owned, pos] = f.layer->removeElement(f.arrow);
    contents.addElement(std::move(owned), pos);

    const Rectangle<double> moved{origBounds.x + 40.0, origBounds.y + 25.0, origBounds.width, origBounds.height};
    contents.updateContent(moved, moved, 0.0, f.layer, f.page, f.control->getUndoRedoHandler(), CURSOR_SELECTION_MOVE);
    auto finalized = contents.makeMoveEffective(moved, moved, 0.0);
    for (auto& [e, idx]: finalized) {
        f.layer->insertElement(std::move(e), idx);
    }

    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::Start).target, 0u);
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::End).target, 0u);
    EXPECT_NEAR(f.arrow->getPoints()[0].x, origPts[0].x + 40.0, 1e-6);
    EXPECT_NEAR(f.arrow->getPoints()[0].y, origPts[0].y + 25.0, 1e-6);

    // One undo restores both bindings and original points
    f.control->getUndoRedoHandler()->undo();
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::Start).target, f.boxA->getId());
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::End).target, f.boxB->getId());
    f.expectArrowBoundExact("after undo body move");
}

TEST(BindingFollow, MultiDragUnfinalisedUnbindUndoRedo) {
    Fixture f;
    const auto origPts = f.arrow->getPoints();

    const Rectangle<double> origBounds(f.arrow->getBoundingBox());
    EditSelectionContents contents(origBounds, origBounds, f.page, f.layer, nullptr);
    auto [owned, pos] = f.layer->removeElement(f.arrow);
    contents.addElement(std::move(owned), pos);

    // Two consecutive moves without calling makeMoveEffective() / bake() in between (e.g. Frame multi-selection)
    const Rectangle<double> moved1{origBounds.x + 15.0, origBounds.y + 10.0, origBounds.width, origBounds.height};
    contents.updateContent(moved1, moved1, 0.0, f.layer, f.page, f.control->getUndoRedoHandler(),
                           CURSOR_SELECTION_MOVE);
    const Rectangle<double> moved2{moved1.x + 25.0, moved1.y + 20.0, moved1.width, moved1.height};
    contents.updateContent(moved2, moved2, 0.0, f.layer, f.page, f.control->getUndoRedoHandler(),
                           CURSOR_SELECTION_MOVE);

    auto finalized = contents.makeMoveEffective(moved2, moved2, 0.0);
    for (auto& [e, idx]: finalized) {
        f.layer->insertElement(std::move(e), idx);
    }

    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::Start).target, 0u);
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::End).target, 0u);
    EXPECT_NEAR(f.arrow->getPoints()[0].x, origPts[0].x + 40.0, 1e-6);
    EXPECT_NEAR(f.arrow->getPoints()[0].y, origPts[0].y + 30.0, 1e-6);

    // Undo second move -> still unbound, at moved1
    f.control->getUndoRedoHandler()->undo();
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::Start).target, 0u);
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::End).target, 0u);
    EXPECT_NEAR(f.arrow->getPoints()[0].x, origPts[0].x + 15.0, 1e-6);
    EXPECT_NEAR(f.arrow->getPoints()[0].y, origPts[0].y + 10.0, 1e-6);

    // Undo first move -> rebound and back on target outlines
    f.control->getUndoRedoHandler()->undo();
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::Start).target, f.boxA->getId());
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::End).target, f.boxB->getId());
    f.expectArrowBoundExact("after undoing both drags");

    // Redo first move -> unbound at moved1 (no double move!)
    f.control->getUndoRedoHandler()->redo();
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::Start).target, 0u);
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::End).target, 0u);
    EXPECT_NEAR(f.arrow->getPoints()[0].x, origPts[0].x + 15.0, 1e-6);
    EXPECT_NEAR(f.arrow->getPoints()[0].y, origPts[0].y + 10.0, 1e-6);

    // Redo second move -> unbound at moved2
    f.control->getUndoRedoHandler()->redo();
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::Start).target, 0u);
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::End).target, 0u);
    EXPECT_NEAR(f.arrow->getPoints()[0].x, origPts[0].x + 40.0, 1e-6);
    EXPECT_NEAR(f.arrow->getPoints()[0].y, origPts[0].y + 30.0, 1e-6);
}

TEST(BindingFollow, ArrowWithTargetStaysBound) {
    Fixture f;
    const auto origPts = f.arrow->getPoints();
    const Rectangle<double> origBounds(Range(f.boxA->getBoundingBox()).unite(Range(f.arrow->getBoundingBox())));
    EditSelectionContents contents(origBounds, origBounds, f.page, f.layer, nullptr);

    auto [ownA, posA] = f.layer->removeElement(f.boxA);
    auto [ownArr, posArr] = f.layer->removeElement(f.arrow);
    contents.addElement(std::move(ownA), posA);
    contents.addElement(std::move(ownArr), posArr);

    const Rectangle<double> moved{origBounds.x + 20.0, origBounds.y + 15.0, origBounds.width, origBounds.height};
    contents.updateContent(moved, moved, 0.0, f.layer, f.page, f.control->getUndoRedoHandler(), CURSOR_SELECTION_MOVE);
    auto finalized = contents.makeMoveEffective(moved, moved, 0.0);
    for (auto& [e, idx]: finalized) {
        f.layer->insertElement(std::move(e), idx);
    }

    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::Start).target, f.boxA->getId());
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::End).target, 0u);
    EXPECT_NEAR(f.arrow->getPoints()[0].x, origPts[0].x + 20.0, 1e-6);
    EXPECT_NEAR(f.arrow->getPoints()[0].y, origPts[0].y + 15.0, 1e-6);
    EXPECT_NEAR(f.arrow->getPoints()[1].x, origPts[1].x + 20.0, 1e-6);
    EXPECT_NEAR(f.arrow->getPoints()[1].y, origPts[1].y + 15.0, 1e-6);

    f.control->getUndoRedoHandler()->undo();
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::Start).target, f.boxA->getId());
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::End).target, f.boxB->getId());
    f.expectArrowBoundExact("after undo arrow+A");
}

TEST(BindingFollow, DeleteTargetDormant) {
    Fixture f;
    const auto ptsBefore = f.arrow->getPoints();

    auto [ownB, posB] = f.layer->removeElement(f.boxB);
    auto del = std::make_unique<DeleteUndoAction>(f.page, true);
    del->addElement(f.layer, std::move(ownB), posB);
    f.control->getUndoRedoHandler()->addUndoAction(std::move(del));

    // End stays put and binding remains dormant in memory
    EXPECT_EQ(f.arrow->getPoints(), ptsBefore);
    EXPECT_EQ(f.arrow->getBinding(ShapeEnd::End).target, f.boxB->getId());

    // Saving while B is deleted omits end=
    SaveHandler saver;
    saver.prepareSave(f.control->getDocument(), {});
    StringOutputStream out;
    saver.saveTo(&out, {});
    EXPECT_NE(out.data.find("start="), std::string::npos);
    EXPECT_EQ(out.data.find("end="), std::string::npos);

    // Undo restores B and binding becomes active again (moving B makes arrow follow)
    f.control->getUndoRedoHandler()->undo();
    f.applyOp(Fixture::Op::MoveB);
    f.expectArrowBoundExact("after restore B and move B");
}

TEST(BindingFollow, SelectionBindingTargetsOpacityZeroAndRestore) {
    Fixture f;
    const auto origPts = f.arrow->getPoints();

    std::vector<const Element*> selected{f.boxB};
    BindingFollower follower(*f.layer, selected);
    ASSERT_FALSE(follower.empty());

    SelectionTransform move;
    move.mx = 50.0;
    move.my = 40.0;
    const Range rg = follower.update(move);
    EXPECT_TRUE(rg.isValid());
    EXPECT_NE(f.arrow->getPoints(), origPts);

    const Range restoreRg = follower.restore();
    EXPECT_TRUE(restoreRg.isValid());
    EXPECT_EQ(f.arrow->getPoints(), origPts);

    // Opacity-0 selected shape is not exposed as a binding target (never falls back to stale layer entry)
    ShapeStyle hidden = f.boxB->getStyle();
    hidden.opacity = 0.0;
    f.boxB->setStyle(hidden);
    SelectionBindingTargets targets(*f.layer, selected, move);
    EXPECT_EQ(targets.find(f.boxB->getId()), nullptr);
}

TEST(BindingFollow, ArrowWithTextStaysBound) {
    Fixture f;
    auto textOwned = std::make_unique<Text>();
    textOwned->setFont(XojFont("Sans", 14));
    textOwned->setText("TextNode");
    textOwned->move(100, 260);
    Text* text = textOwned.get();
    f.layer->addElement(std::move(textOwned));

    const auto textGeom = xoj::shape::bindTargetGeometry(*text);
    ASSERT_TRUE(textGeom.has_value());
    const P anchor = xoj::shape::computeAnchor(*text, {textGeom->centre.x + textGeom->halfWidth, textGeom->centre.y});
    const P startPt = xoj::shape::anchoredBoundPoint(*text, anchor);

    auto textArrowOwned = Shape::makeLinear(ShapeKind::Arrow, {startPt, {320, 260}}, Color(0x000000U), ShapeStyle{});
    textArrowOwned->setBinding(ShapeEnd::Start, {text->getId(), anchor});
    Shape* textArrow = textArrowOwned.get();
    f.layer->addElement(std::move(textArrowOwned));

    Range combined(text->getBoundingBox());
    combined = combined.unite(Range(textArrow->getBoundingBox()));
    const Rectangle<double> origBounds(combined.minX, combined.minY, combined.getWidth(), combined.getHeight());

    EditSelectionContents contents(origBounds, origBounds, f.page, f.layer, nullptr);
    auto [ownText, posText] = f.layer->removeElement(text);
    auto [ownArrow, posArrow] = f.layer->removeElement(textArrow);
    contents.addElement(std::move(ownText), posText);
    contents.addElement(std::move(ownArrow), posArrow);

    const Rectangle<double> moved{origBounds.x + 50.0, origBounds.y + 30.0, origBounds.width, origBounds.height};
    contents.updateContent(moved, moved, 0.0, f.layer, f.page, f.control->getUndoRedoHandler(), CURSOR_SELECTION_MOVE);
    auto finalized = contents.makeMoveEffective(moved, moved, 0.0);
    for (auto& [e, idx]: finalized) {
        f.layer->insertElement(std::move(e), idx);
    }

    EXPECT_EQ(textArrow->getBinding(ShapeEnd::Start).target, text->getId());
    ASSERT_TRUE(textArrow->getBinding(ShapeEnd::Start).anchor.has_value());
    EXPECT_NEAR(textArrow->getBinding(ShapeEnd::Start).anchor->x, anchor.x, 1e-6);
    EXPECT_NEAR(textArrow->getBinding(ShapeEnd::Start).anchor->y, anchor.y, 1e-6);
}

namespace {
std::string makeFollowTestPngBytes(int w, int h) {
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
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

TEST(BindingFollow, TexImageAndImageFollowTransformAndStayBoundInSelection) {
    Fixture f;

    auto texOwned = std::make_unique<TexImage>();
    texOwned->setText("a+b");
    ASSERT_TRUE(texOwned->loadData(makeFollowTestPngBytes(60, 30)));
    texOwned->move(80, 340);
    TexImage* tex = texOwned.get();
    f.layer->addElement(std::move(texOwned));

    auto imgOwned = std::make_unique<Image>();
    imgOwned->setNaturalSize({80.0, 50.0});
    imgOwned->move(80, 420);
    Image* img = imgOwned.get();
    f.layer->addElement(std::move(imgOwned));

    const auto checkTarget = [&](RectangularElement* target, const char* label) {
        SCOPED_TRACE(label);
        const auto geom = xoj::shape::bindTargetGeometry(*target);
        ASSERT_TRUE(geom.has_value());
        const P anchor = xoj::shape::computeAnchor(*target, {geom->centre.x + geom->halfWidth, geom->centre.y});
        const P startPt = xoj::shape::anchoredBoundPoint(*target, anchor);

        auto arrowOwned =
                Shape::makeLinear(ShapeKind::Arrow, {startPt, {320, geom->centre.y}}, Color(0x000000U), ShapeStyle{});
        arrowOwned->setBinding(ShapeEnd::Start, {target->getId(), anchor});
        Shape* arrow = arrowOwned.get();
        f.layer->addElement(std::move(arrowOwned));

        const auto origPts = arrow->getPoints();
        std::vector<const Element*> selected{target};
        BindingFollower follower(*f.layer, selected);
        ASSERT_FALSE(follower.empty());

        // Move
        SelectionTransform move;
        move.mx = 30.0;
        move.my = -20.0;
        EXPECT_TRUE(follower.update(move).isValid());
        EXPECT_NEAR(arrow->getPoints()[0].x, origPts[0].x + 30.0, 1e-4);
        EXPECT_NEAR(arrow->getPoints()[0].y, origPts[0].y - 20.0, 1e-4);

        // Scale + Rotate
        SelectionTransform xform;
        xform.scale = true;
        xform.sx0 = geom->centre.x;
        xform.sy0 = geom->centre.y;
        xform.fx = 1.5;
        xform.fy = 1.25;
        xform.rotate = true;
        xform.rx = geom->centre.x;
        xform.ry = geom->centre.y;
        xform.angle = 0.4;
        EXPECT_TRUE(follower.update(xform).isValid());
        EXPECT_NE(arrow->getPoints(), origPts);

        EXPECT_TRUE(follower.restore().isValid());
        EXPECT_EQ(arrow->getPoints(), origPts);

        // Move target + arrow together via EditSelectionContents: binding preserved
        Range combined(target->getBoundingBox());
        combined = combined.unite(Range(arrow->getBoundingBox()));
        const Rectangle<double> origBounds(combined.minX, combined.minY, combined.getWidth(), combined.getHeight());
        EditSelectionContents contents(origBounds, origBounds, f.page, f.layer, nullptr);
        auto [ownTarget, posTarget] = f.layer->removeElement(target);
        auto [ownArrow, posArrow] = f.layer->removeElement(arrow);
        contents.addElement(std::move(ownTarget), posTarget);
        contents.addElement(std::move(ownArrow), posArrow);

        const Rectangle<double> moved{origBounds.x + 25.0, origBounds.y + 15.0, origBounds.width, origBounds.height};
        contents.updateContent(moved, moved, 0.0, f.layer, f.page, f.control->getUndoRedoHandler(),
                               CURSOR_SELECTION_MOVE);
        auto finalized = contents.makeMoveEffective(moved, moved, 0.0);
        for (auto& [e, idx]: finalized) {
            f.layer->insertElement(std::move(e), idx);
        }

        EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, target->getId());
        ASSERT_TRUE(arrow->getBinding(ShapeEnd::Start).anchor.has_value());
        EXPECT_NEAR(arrow->getBinding(ShapeEnd::Start).anchor->x, anchor.x, 1e-6);
        EXPECT_NEAR(arrow->getBinding(ShapeEnd::Start).anchor->y, anchor.y, 1e-6);
    };

    checkTarget(tex, "TexImage");
    checkTarget(img, "Image");
}
