/*
 * Xournal++
 *
 * GTK4 integration tests for the Pages sidebar of a document with more pages than fit in it. They look at the cards in
 * the visible part of the list only.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../CanvasPicture.h"
#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/jobs/Job.h"
#include "control/pages/PageController.h"
#include "gui/sidebar/Sidebar.h"
#include "gui/sidebar/previews/page/SidebarPreviewPages.h"
#include "model/Document.h"
#include "model/DocumentWrite.h"
#include "model/Layer.h"
#include "model/PageType.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"

#include "SidebarGtkFixture.h"

namespace {
using namespace xoj::sidebar_test;

class SidebarManyPagesGtkTest: public SidebarGtkFixture {
protected:
    /// Pages which can be told apart by the width of their miniatures, with the first one current
    void makeDistinctPages(size_t count) {
        showTab(PAGES_TAB);
        edit([&](const DocumentWrite& write) {
            while (control->getDocument()->getPageCount() < count) {
                control->getDocument()->addPage(write, std::make_shared<XojPage>(100, 100));
            }
            for (size_t i = 0; i < count; ++i) {
                control->getDocument()->getPage(i)->setSize(write, widthOf(i), 500);
                // No ruling under a pixel looked at
                control->getDocument()->getPage(i)->setBackgroundType(write, PageType("plain"));
            }
        });
        control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);
        goTo(0);
    }
    static double widthOf(size_t i) { return 200 + 6 * static_cast<double>(i % 100); }

    void goTo(size_t page) {
        control->getScrollHandler()->jumpToPage(page);
        control->firePageSelected(page);
        GtkWidget* box = findWidget(GTK_WIDGET(control->getGtkWindow()), [](GtkWidget* c) {
            return g_strcmp0(gtk_widget_get_name(c), "pagesFlowBox") == 0 && gtk_widget_get_mapped(c);
        });
        if (box) {
            // First frame lays out the list (which may queue scrollIdle); second frame allocates after scrolling
            waitForFrame(box);
            waitForFrame(box);
        } else {
            runMainLoop(20);
        }
    }

    GtkWidget* scroller() const { return scrollerOf(flowBox()); }
    GtkAdjustment* position() const { return gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller())); }
    void scrollListTo(double value) {
        gtk_adjustment_set_value(position(), value);
        waitForFrame(flowBox());
    }

    /// The number of a card which is at least partly in the visible part of the list
    std::optional<size_t> numberInSight(GtkWidget* c) const {
        const std::string number = numberOn(c);
        if (number.empty()) {
            return std::nullopt;
        }
        const auto bounds = boundsIn(c, scroller());
        if (bounds.size.height <= 0 || bounds.origin.y + bounds.size.height <= 0 ||
            bounds.origin.y >= static_cast<float>(gtk_widget_get_height(scroller()))) {
            return std::nullopt;
        }
        return std::stoul(number) - 1;
    }
    std::vector<size_t> inSight() const {
        std::vector<size_t> res;
        for (GtkWidget* c = gtk_widget_get_first_child(flowBox()); c; c = gtk_widget_get_next_sibling(c)) {
            if (const auto number = numberInSight(c)) {
                res.push_back(*number);
            }
        }
        std::sort(res.begin(), res.end());
        return res;
    }
    bool isWhollyInSight(size_t page) const {
        GtkWidget* c = card(static_cast<int>(page));
        if (!c) {
            return false;
        }
        const auto bounds = boundsIn(c, scroller());
        return bounds.size.height > 0 && bounds.origin.y >= -1 &&
               bounds.origin.y + bounds.size.height <= static_cast<float>(gtk_widget_get_height(scroller())) + 1;
    }

    static GtkWidget* miniatureOf(GtkWidget* card) {
        return findWidget(card, [](GtkWidget* w) { return GTK_IS_DRAWING_AREA(w); });
    }
    /// Of the middle of the miniature of a page; white without a card
    uint32_t colorOf(int page) const {
        GtkWidget* c = card(page);
        if (!c || gtk_widget_get_width(miniatureOf(c)) == 0) {
            return 0xffffff;
        }
        const auto picture = canvasPicture(miniatureOf(c));
        return picture.pixels[static_cast<size_t>(picture.height / 2 * picture.width + picture.width / 2)] & 0xffffffU;
    }
    /// As the sidebar has it: as large as possible within 128x188 pixels and 17% of the page
    static int miniatureWidth(const XojPage& page) {
        const double zoom = std::min({0.17, 128 / page.getWidth(), 188 / page.getHeight()});
        return static_cast<int>(page.getWidth() * zoom);
    }

    /// The visible part of the list has no holes and shows the pages which the document has there, marked as they are
    void expectRightCards() const {
        const Document& doc = *control->getDocument();
        const auto pages = inSight();
        ASSERT_FALSE(pages.empty());
        const auto selected = sidebar()->getSelectedPages();
        for (size_t n = 0; n < pages.size(); ++n) {
            const size_t page = pages[n];
            ASSERT_EQ(page, pages.front() + n) << "a hole";
            ASSERT_LT(page, doc.getPageCount());
            GtkWidget* c = card(static_cast<int>(page));
            EXPECT_EQ(gtk_widget_get_width(miniatureOf(c)), miniatureWidth(*doc.getPage(page))) << "page " << page;
            EXPECT_EQ(gtk_widget_has_css_class(cardBox(c), "is-current"), page == control->getCurrentPageNo())
                    << "page " << page;
            EXPECT_EQ(gtk_widget_has_css_class(cardBox(c), "is-selected"),
                      std::binary_search(selected.begin(), selected.end(), page))
                    << "page " << page;
        }
        const auto first = boundsIn(card(static_cast<int>(pages.front())), scroller());
        const auto last = boundsIn(card(static_cast<int>(pages.back())), scroller());
        const auto height = static_cast<float>(gtk_widget_get_height(scroller()));
        // The space between two rows is 8
        EXPECT_TRUE(pages.front() == 0 || first.origin.y <= 8) << "nothing above page " << pages.front();
        EXPECT_TRUE(pages.back() + 1 == doc.getPageCount() || last.origin.y + last.size.height >= height - 8)
                << "nothing below page " << pages.back();
    }

    void openALongDocumentAtPage41() {
        showTab(PAGES_TAB);
        ASSERT_EQ(control->getDocument()->getPageCount(), 1U);
        runMainLoop(100);
        edit([&](const DocumentWrite& write) {
            control->getDocument()->getPage(0)->setSize(write, 300, 500);
            while (control->getDocument()->getPageCount() < 80) {
                control->getDocument()->addPage(write, std::make_shared<XojPage>(300, 500));
            }
        });
        control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);
        control->getScrollHandler()->jumpToPage(40);
        control->firePageSelected(size_t{40});
        runMainLoop(500);
        ASSERT_EQ(control->getCurrentPageNo(), 40U);
        EXPECT_TRUE(isWhollyInSight(40)) << "in sight: " << inSight().front() + 1 << " to " << inSight().back() + 1;
    }

    /// Until all which are ordered are drawn and on screen
    void waitForPictures() {
        /// Runs when no preview is left to be drawn
        class LastJob final: public Job {
        public:
            explicit LastJob(std::promise<void>& reached): reached(reached) {}
            JobType getType() override { return JOB_TYPE_BLOCKING; }

        protected:
            void run() override { this->reached.set_value(); }

        private:
            std::promise<void>& reached;
        };
        std::promise<void> reached;
        auto* job = new LastJob(reached);
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
        auto done = reached.get_future();
        EXPECT_TRUE(waitFor([&] { return done.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }));
        runMainLoop(10);
    }

    void ctrlSpace(int page) { pressKey(card(page), GDK_KEY_space, GDK_CONTROL_MASK); }
};

TEST_F(SidebarManyPagesGtkTest, everyPageIsFoundByScrolling) {
    makeDistinctPages(80);
    size_t next = 0;
    while (true) {
        expectRightCards();
        const auto pages = inSight();
        ASSERT_FALSE(HasFailure());
        ASSERT_LE(pages.front(), next) << "a page was left out";
        next = std::max(next, pages.back() + 1);
        const double before = gtk_adjustment_get_value(position());
        scrollListTo(before + gtk_adjustment_get_page_size(position()) * 0.7);
        if (gtk_adjustment_get_value(position()) == before) {
            break;
        }
    }
    EXPECT_EQ(next, 80U);
    scrollListTo(0);
    expectRightCards();
}

TEST_F(SidebarManyPagesGtkTest, aCurrentPageFarAwayComesIntoSightAndIsMarked) {
    makeDistinctPages(80);
    for (const size_t page: {60U, 5U, 79U, 0U, 41U}) {
        SCOPED_TRACE(page);
        goTo(page);
        EXPECT_TRUE(isWhollyInSight(page));
        expectRightCards();
    }
}

/// The list is as wide as the sidebar lets it: the page at hand is found again after the columns have changed
TEST_F(SidebarManyPagesGtkTest, cardsFillTheVisiblePartAtEveryWidth) {
    makeDistinctPages(80);
    goTo(40);
    for (const int width: {180, 500, 270}) {
        SCOPED_TRACE(width);
        setWidth(width);
        expectRightCards();
        goTo(41);
        goTo(40);
        EXPECT_TRUE(isWhollyInSight(40));
        expectRightCards();
    }
}

TEST_F(SidebarManyPagesGtkTest, aSelectionReachesOverPagesOutOfSight) {
    makeDistinctPages(80);
    ctrlSpace(1);
    scrollListTo(gtk_adjustment_get_upper(position()));
    expectRightCards();
    pressKey(card(78), GDK_KEY_space, GDK_SHIFT_MASK);
    const auto selected = sidebar()->getSelectedPages();
    ASSERT_EQ(selected.size(), 78U);
    EXPECT_EQ(selected.front(), 1U);
    EXPECT_EQ(selected.back(), 78U);
    for (const double part: {1.0, 0.5, 0.0}) {
        SCOPED_TRACE(part);
        scrollListTo(part * gtk_adjustment_get_upper(position()));
        expectRightCards();
    }
    pressKey(flowBox(), GDK_KEY_Escape);
    EXPECT_TRUE(sidebar()->getSelectedPages().empty());
    scrollListTo(gtk_adjustment_get_upper(position()));
    expectRightCards();
}

/// That the list scrolls along takes an active window: see pages.many_previews_keyboard of the end-to-end tests
TEST_F(SidebarManyPagesGtkTest, theArrowKeysGoOnFromTheFocusedPageWhereverTheListIs) {
    makeDistinctPages(80);
    GtkWidget* window = GTK_WIDGET(control->getGtkWindow());
    const auto focused = [&] {
        GtkWidget* focus = gtk_root_get_focus(GTK_ROOT(window));
        return focus ? numberOn(focus) : std::string();
    };
    ASSERT_TRUE(gtk_widget_grab_focus(card(2)));
    for (int i = 0; i < 30; ++i) {
        gtk_widget_child_focus(window, GTK_DIR_RIGHT);
        ASSERT_EQ(focused(), std::to_string(4 + i));
        runMainLoop(10);
    }
    scrollListTo(0);
    ASSERT_EQ(focused(), "33") << "scrolling does not take the focus away";
    gtk_widget_child_focus(window, GTK_DIR_LEFT);
    EXPECT_EQ(focused(), "32");
    waitForFrame(flowBox());
    expectRightCards();
}

TEST_F(SidebarManyPagesGtkTest, aPageIsDraggedToAPlaceWhichWasOutOfSight) {
    makeDistinctPages(80);
    const auto before = pages();
    const FoundController source = findController(card(1), GTK_TYPE_DRAG_SOURCE);
    ASSERT_TRUE(source);
    g_object_ref(source.controller);
    const auto start = translate(card(1), source.widget, 20, 20);
    GdkContentProvider* content = nullptr;
    g_signal_emit_by_name(source.controller, "prepare", static_cast<double>(start.x), static_cast<double>(start.y),
                          &content);
    ASSERT_NE(content, nullptr);
    g_signal_emit_by_name(source.controller, "drag-begin", static_cast<GdkDrag*>(nullptr));
    EXPECT_TRUE(gtk_widget_has_css_class(cardBox(card(1)), "dnd-dragging"));

    scrollListTo(gtk_adjustment_get_upper(position()));  // As it does while the pointer is held at the edge
    ASSERT_NE(card(78), nullptr);
    const auto target = boundsIn(card(78), scroller());
    const FoundController drop = findController(flowBox(), GTK_TYPE_DROP_TARGET);
    ASSERT_TRUE(drop);
    const auto at = translate(scroller(), drop.widget, target.origin.x + 3, target.origin.y + 3);
    GValue value = G_VALUE_INIT;
    g_value_init(&value, gtk_drop_target_get_gtypes(GTK_DROP_TARGET(drop.controller), nullptr)[0]);
    ASSERT_TRUE(gdk_content_provider_get_value(content, &value, nullptr));
    gboolean handled = false;
    g_signal_emit_by_name(drop.controller, "drop", &value, static_cast<double>(at.x), static_cast<double>(at.y),
                          &handled);
    g_value_unset(&value);
    EXPECT_TRUE(handled);
    g_signal_emit_by_name(source.controller, "drag-end", static_cast<GdkDrag*>(nullptr), FALSE);
    g_object_unref(content);
    g_object_unref(source.controller);
    waitForFrame(flowBox());
    waitForFrame(flowBox());

    EXPECT_EQ(pages()[77], before[1]) << "before the page it was dropped on";
    EXPECT_EQ(pages()[78], before[78]);
    expectRightCards();
    scrollListTo(0);
    expectRightCards();
    EXPECT_FALSE(gtk_widget_has_css_class(cardBox(card(1)), "dnd-dragging"));
}

TEST_F(SidebarManyPagesGtkTest, screenReadersHearThePageOfACardFarDown) {
    makeDistinctPages(80);
    goTo(66);
    const auto expectLabel = [&](int page, const char* label, bool selected) {
        char* wrong = gtk_test_accessible_check_property(GTK_ACCESSIBLE(card(page)), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                                         label, nullptr);
        EXPECT_EQ(wrong, nullptr) << wrong;
        g_free(wrong);
        wrong = gtk_test_accessible_check_state(GTK_ACCESSIBLE(card(page)), GTK_ACCESSIBLE_STATE_SELECTED, selected);
        EXPECT_EQ(wrong, nullptr) << wrong;
        g_free(wrong);
        EXPECT_EQ(gtk_accessible_get_accessible_role(GTK_ACCESSIBLE(card(page))), GTK_ACCESSIBLE_ROLE_GRID_CELL);
    };
    expectLabel(66, "Page 67, current page", true);
    expectLabel(67, "Page 68", false);
    const auto expectPosition = [&](int page, int count) {
        const auto check = [&](GtkAccessibleRelation relation, int value) {
            char* wrong = gtk_test_accessible_check_relation(GTK_ACCESSIBLE(card(page)), relation, value);
            EXPECT_EQ(wrong, nullptr) << wrong;
            g_free(wrong);
        };
        check(GTK_ACCESSIBLE_RELATION_POS_IN_SET, page + 1);
        check(GTK_ACCESSIBLE_RELATION_SET_SIZE, count);
    };
    expectPosition(66, 80);
    expectPosition(67, 80);
    control->getPageController().deletePages({2});
    runMainLoop();
    expectPosition(66, 79);
    EXPECT_EQ(gtk_accessible_get_accessible_role(GTK_ACCESSIBLE(flowBox())), GTK_ACCESSIBLE_ROLE_GRID);
}

/// The picture of a page comes when the page is scrolled to, and follows a change of the page while it was away
TEST_F(SidebarManyPagesGtkTest, thePictureOfAPageIsRightWheneverItComesIntoSight) {
    makeDistinctPages(80);
    const auto paint = [&](size_t page, uint32_t rgb) {
        edit([&](const DocumentWrite& write) {
            control->getDocument()->getPage(page)->setBackgroundColor(write, Color(0xff000000U | rgb));
        });
        control->firePageChanged(page);
    };
    paint(70, 0x2040c0);
    goTo(70);
    EXPECT_TRUE(waitFor([&] { return colorOf(70) == 0x2040c0; })) << std::hex << colorOf(70);
    goTo(0);
    paint(70, 0xc04020);
    goTo(70);
    EXPECT_TRUE(waitFor([&] { return colorOf(70) == 0xc04020; })) << std::hex << colorOf(70);

    // A setting which changes all pictures
    paint(70, 0xffffff);
    EXPECT_TRUE(waitFor([&] { return colorOf(70) == 0xffffff; })) << std::hex << colorOf(70);
    goTo(0);
    RecolorParameters params;
    params.recolorizeSidebarMiniatures = true;
    params.recolor = Recolor(ColorU8(0x00, 0x00, 0xff, 0xff), ColorU8(0x00, 0x00, 0x00, 0xff));
    control->getSettings()->setRecolorParameters(std::move(params));
    goTo(70);
    EXPECT_TRUE(waitFor([&] { return colorOf(70) == 0x0000ff; })) << std::hex << colorOf(70);
}

/// Pages come, go, move and change their size, in and out of sight, also several times before the list is laid out
TEST_F(SidebarManyPagesGtkTest, theListFollowsAnyChangesOfThePages) {
    std::mt19937 random(20261231);  // NOLINT(cert-msc51-cpp): the same steps in every run
    makeDistinctPages(60);
    Document* doc = control->getDocument();
    const auto anyPage = [&] { return random() % doc->getPageCount(); };
    for (int step = 0; step < 120; ++step) {
        SCOPED_TRACE(step);
        switch (random() % 9) {
            case 0:
                control->getPageBackgroundChangeController()->insertNewPage(random() % (doc->getPageCount() + 1),
                                                                            random() % 2 == 0);
                break;
            case 1:
                control->getPageController().deletePages({anyPage()});
                break;
            case 2:
                control->getPageController().movePages({anyPage()}, random() % (doc->getPageCount() + 1));
                break;
            case 3:
                control->getUndoRedoHandler()->undo();
                break;
            case 4:
                control->getUndoRedoHandler()->redo();
                break;
            case 5: {
                const size_t page = anyPage();
                edit([&](const DocumentWrite& write) {
                    doc->getPage(page)->setSize(write, 100 + static_cast<double>(random() % 900),
                                                100 + static_cast<double>(random() % 900));
                });
                control->firePageSizeChanged(page);
                break;
            }
            case 6:
                control->getPageController().duplicatePages({anyPage(), anyPage()});
                break;
            case 7: {
                const size_t page = anyPage();
                control->getScrollHandler()->jumpToPage(page);
                control->firePageSelected(page);
                break;
            }
            default:
                gtk_adjustment_set_value(
                        position(), gtk_adjustment_get_upper(position()) * static_cast<double>(random() % 100) / 100);
        }
        if (random() % 3 == 0) {
            waitForFrame(flowBox());
            waitForFrame(flowBox());
            expectRightCards();
            ASSERT_FALSE(HasFailure());
        }
    }
}

/// Much changes while nobody sees the list
TEST_F(SidebarManyPagesGtkTest, changesBehindAHiddenListAreThereWhenItIsShown) {
    makeDistinctPages(60);
    goTo(50);
    const auto change = [&] {
        control->getPageController().deletePages({2, 3, 51});
        control->getPageController().movePages({10}, 55);
        control->getPageBackgroundChangeController()->insertNewPage(0, false);
        goTo(30);
    };
    showTab(LAYERS_TAB);
    change();
    showTab(PAGES_TAB);
    EXPECT_TRUE(waitFor([&] { return isWhollyInSight(30); }));
    expectRightCards();

    control->setShowSidebar(false);
    ASSERT_TRUE(waitFor([this] { return isSidebarOut(*window); }));
    change();
    control->setShowSidebar(true);
    ASSERT_TRUE(waitFor([this] { return !isSidebarOut(*window); }));
    EXPECT_TRUE(waitFor([&] { return isWhollyInSight(control->getCurrentPageNo()); }));
    expectRightCards();
}

TEST_F(SidebarManyPagesGtkTest, aShorterDocumentTakesThePlaceOfALongOne) {
    makeDistinctPages(80);
    goTo(79);
    ctrlSpace(78);
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    runMainLoop();
    EXPECT_EQ(inSight(), std::vector<size_t>{0});
    expectRightCards();
    makeDistinctPages(80);
    expectRightCards();
    EXPECT_EQ(inSight().front(), 0U);
}

/// The cost of the list does not grow with the document
TEST_F(SidebarManyPagesGtkTest, onlyThePagesNearTheVisiblePartHaveCards) {
    makeDistinctPages(800);
    const auto countCards = [&] {
        size_t count = 0;
        for (GtkWidget* c = gtk_widget_get_first_child(flowBox()); c; c = gtk_widget_get_next_sibling(c)) {
            count += numberOn(c).empty() ? 0 : 1;
        }
        return count;
    };
    for (const double part: {0.0, 0.3, 1.0, 0.5}) {
        scrollListTo(part * gtk_adjustment_get_upper(position()));
        EXPECT_LE(countCards(), 5 * inSight().size() + 5);
        expectRightCards();
    }
}

/// Scrolling back shows a page at once and not an empty card until it is drawn once more
TEST_F(SidebarManyPagesGtkTest, aCardWhichComesBackHasItsPicture) {
    makeDistinctPages(80);
    edit([&](const DocumentWrite& write) {
        control->getDocument()->getPage(1)->setBackgroundColor(write, Color(0xff2040c0U));
    });
    control->firePageChanged(1);
    ASSERT_TRUE(waitFor([&] { return colorOf(1) == 0x2040c0; })) << std::hex << colorOf(1);
    scrollListTo(gtk_adjustment_get_upper(position()));
    ASSERT_EQ(card(1), nullptr);

    control->getScheduler()->stop();  // Nothing is drawn from now on
    scrollListTo(0);
    ASSERT_NE(card(1), nullptr);
    EXPECT_EQ(colorOf(1), 0x2040c0U);
    control->getScheduler()->start();
}

/// Cards go away with their pictures ordered, being drawn or on the way back
TEST_F(SidebarManyPagesGtkTest, cardsComeAndGoWhilePicturesAreDrawn) {
    const PoisonFreedMemory poison;
    makeDistinctPages(300);
    std::mt19937 random(7);  // NOLINT(cert-msc51-cpp): the same steps in every run
    for (int step = 0; step < 150; ++step) {
        gtk_adjustment_set_value(position(), random() % static_cast<unsigned>(gtk_adjustment_get_upper(position())));
        if (step % 10 == 0) {
            control->firePageChanged(random() % control->getDocument()->getPageCount());
        }
        if (step % 40 == 39) {
            control->getPageController().deletePages({random() % control->getDocument()->getPageCount()});
        }
        runMainLoop(static_cast<int>(random() % 25));
    }
    runMainLoop();
    expectRightCards();
}

/// The list was one column wide for a short document. The next document has more columns
TEST_F(SidebarManyPagesGtkTest, theCurrentPageIsInSightWhenAWideListGetsMorePages) {
    setWidth(500);
    openALongDocumentAtPage41();
}
/// In a sidebar as wide as it is by default, where the columns stay as they are. Unlike the test above, this one does
/// not show that the list waits for its layout before it scrolls
TEST_F(SidebarManyPagesGtkTest, aLongDocumentAfterOneOfOnePageOpensWithItsCurrentPageInSight) {
    openALongDocumentAtPage41();
}

/// The same, with the sidebar made wider while another tab is shown
TEST_F(SidebarManyPagesGtkTest, theCurrentPageIsInSightAfterTheWidthChangedBehindAnotherTab) {
    setWidth(180);
    makeDistinctPages(80);
    runMainLoop(200);
    showTab(LAYERS_TAB);
    setWidth(500);
    control->getScrollHandler()->jumpToPage(40);
    control->firePageSelected(size_t{40});
    runMainLoop(100);
    showTab(PAGES_TAB);
    runMainLoop(500);
    EXPECT_TRUE(isWhollyInSight(40)) << "in sight: " << inSight().front() + 1 << " to " << inSight().back() + 1;
}

/// A page changes and then gets another size before the picture of the change is drawn
TEST_F(SidebarManyPagesGtkTest, aPageResizedWhileItsPictureIsOrderedGetsARightPicture) {
    makeDistinctPages(3);
    runMainLoop(300);
    control->getScheduler()->stop();
    edit([&](const DocumentWrite& write) {
        control->getDocument()->getPage(1)->setBackgroundColor(write, Color(0xff2040c0U));
    });
    control->firePageChanged(1);
    edit([&](const DocumentWrite& write) { control->getDocument()->getPage(1)->setSize(write, 700, 700); });
    control->firePageSizeChanged(1);
    control->getScheduler()->start();
    runMainLoop(800);
    GtkWidget* miniature = miniatureOf(card(1));
    const auto picture = canvasPicture(miniature);
    const auto at = [&](double x, double y) {
        return picture.pixels[static_cast<size_t>(picture.height * y) * static_cast<size_t>(picture.width) +
                              static_cast<size_t>(picture.width * x)] &
               0xffffffU;
    };
    EXPECT_EQ(at(0.2, 0.5), 0x2040c0U) << std::hex << at(0.2, 0.5);
    EXPECT_EQ(at(0.9, 0.5), 0x2040c0U) << std::hex << at(0.9, 0.5);
}

/// Cards of one column do not lie on each other and the numbers fit after a change of the font size and of the style
TEST_F(SidebarManyPagesGtkTest, theRowsFollowTheFontSizeAndTheNumberingStyle) {
    setWidth(180);
    makeDistinctPages(120);
    goTo(98);
    const auto check = [&](const char* what) {
        SCOPED_TRACE(what);
        runMainLoop(400);
        float below = -1;
        for (const size_t page: inSight()) {
            GtkWidget* c = card(static_cast<int>(page));
            const auto bounds = boundsIn(c, flowBox());
            int least = 0;
            gtk_widget_measure(c, GTK_ORIENTATION_VERTICAL, -1, &least, nullptr, nullptr, nullptr);
            EXPECT_EQ(static_cast<int>(bounds.size.height), least) << page;
            EXPECT_TRUE(below < 0 || std::abs(bounds.origin.y - below - 8) < 1) << page;
            below = bounds.origin.y + bounds.size.height;
        }
    };
    check("before");
    GtkSettings* settings = gtk_settings_get_default();
    int dpi = 0;
    g_object_get(settings, "gtk-xft-dpi", &dpi, nullptr);
    g_object_set(settings, "gtk-xft-dpi", 2 * (dpi > 0 ? dpi : 96 * 1024), nullptr);
    check("larger font");
    g_object_set(settings, "gtk-xft-dpi", dpi, nullptr);
    check("font as before");
    for (const auto style: {SidebarNumberingStyle::NONE, SidebarNumberingStyle::NUMBER_WITH_CIRCULAR_BACKGROUND,
                            SidebarNumberingStyle::NUMBER_BELOW_PREVIEW}) {
        control->getSettings()->setSidebarNumberingStyle(style);
        check("style");
    }
}

/// The context menu of a card stays usable when its card goes away
TEST_F(SidebarManyPagesGtkTest, theCardOfAnOpenContextMenuGoesAway) {
    const PoisonFreedMemory poison;
    makeDistinctPages(200);
    for (int round = 0; round < 5; ++round) {
        goTo(0);  // A page which is current already is not scrolled to
        goTo(1);
        SCOPED_TRACE(round);
        ASSERT_NE(card(1), nullptr);
        ASSERT_TRUE(gtk_widget_grab_focus(card(1)));
        pressKey(card(1), GDK_KEY_Menu);
        runMainLoop(100);
        scrollListTo(gtk_adjustment_get_upper(position()));
        if (round % 2 == 0) {
            control->getPageController().deletePages({1});
        }
        runMainLoop(50);
        GtkWidget* menu = findWidget(GTK_WIDGET(control->getGtkWindow()),
                                     [](GtkWidget* w) { return GTK_IS_POPOVER_MENU(w) && gtk_widget_get_mapped(w); });
        if (menu) {
            gtk_popover_popdown(GTK_POPOVER(menu));
        }
        runMainLoop(200);
        expectRightCards();
    }
}

TEST_F(SidebarManyPagesGtkTest, theWindowGoesAwayWithPicturesOrdered) {
    const PoisonFreedMemory poison;
    makeDistinctPages(300);
    for (int i = 0; i < 20; ++i) {
        gtk_adjustment_set_value(position(), i * 700.0);
        runMainLoop(5);
    }
    control->firePageSelected(size_t{200});  // Goes away with all of it ordered
}

/// What GTK gives the focus to when the focused card is gone must not take the list away from the current page
TEST_F(SidebarManyPagesGtkTest, theListStaysAtTheCurrentPageWhenTheFocusedPageIsDeleted) {
    makeDistinctPages(80);
    goTo(40);
    ASSERT_TRUE(gtk_widget_grab_focus(card(40)));
    runMainLoop(30);
    control->getPageController().deletePages({40});
    runMainLoop(500);
    EXPECT_TRUE(isWhollyInSight(control->getCurrentPageNo()))
            << "current " << control->getCurrentPageNo() + 1 << ", in sight: " << inSight().front() + 1 << " to "
            << inSight().back() + 1;
}

/// The picture of a change is still ordered when its card goes away. The old one must not pass for it afterwards
TEST_F(SidebarManyPagesGtkTest, aPageChangedRightBeforeItGoesOutOfSightGetsItsPicture) {
    makeDistinctPages(80);
    const auto shows = [&](uint32_t rgb) { return waitFor([&] { return colorOf(0) == rgb; }); };
    edit([&](const DocumentWrite& write) {
        control->getDocument()->getPage(0)->setBackgroundColor(write, Color(0xffc04020U));
    });
    control->firePageChanged(0);
    ASSERT_TRUE(shows(0xc04020)) << std::hex << colorOf(0);
    waitForPictures();
    control->getScheduler()->stop();
    edit([&](const DocumentWrite& write) {
        control->getDocument()->getPage(0)->setBackgroundColor(write, Color(0xff2040c0U));
    });
    control->firePageChanged(0);
    scrollListTo(gtk_adjustment_get_upper(position()));
    ASSERT_EQ(card(0), nullptr);
    control->getScheduler()->start();
    scrollListTo(0);
    EXPECT_TRUE(shows(0x2040c0)) << std::hex << colorOf(0) << " for good";
}

/// The card, the page and at last the window go away while a page is drawn which takes long
TEST_F(SidebarManyPagesGtkTest, cardsGoAwayWhileAHeavyPageIsDrawn) {
    const PoisonFreedMemory poison;
    makeDistinctPages(80);
    edit([&](const DocumentWrite& write) {
        for (int n = 0; n < 500; ++n) {
            auto stroke = std::make_unique<Stroke>();
            for (int i = 0; i < 200; ++i) {
                stroke->addPoint(Point((n * 7 + i * 13) % 190, (n * 3 + i * 29) % 490));
            }
            stroke->setWidth(2);
            control->getDocument()->getPage(2)->getSelectedLayer()->addElement(write, std::move(stroke));
        }
    });
    const PageRef heavy = control->getDocument()->getPage(2);
    const auto startDrawing = [&] {
        scrollListTo(0);
        ASSERT_NE(card(2), nullptr);
        control->firePageChanged(2);
        g_usleep(5000);
    };
    for (int round = 0; round < 4; ++round) {
        startDrawing();
        scrollListTo(gtk_adjustment_get_upper(position()));
        ASSERT_EQ(card(2), nullptr);
    }
    startDrawing();
    control->getPageController().deletePages({2});
    runMainLoop();
    control->getUndoRedoHandler()->undo();
    runMainLoop();
    ASSERT_EQ(control->getDocument()->getPage(2), heavy);
    expectRightCards();
    startDrawing();
    control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);
    runMainLoop();
    expectRightCards();
    startDrawing();
}

/// The pictures of pages which have gone out of sight take a limited amount of memory
TEST_F(SidebarManyPagesGtkTest, thePicturesOutOfSightDoNotPileUp) {
    constexpr size_t COUNT = 600;
    showTab(LAYERS_TAB);
    edit([&](const DocumentWrite& write) {
        control->getDocument()->getPage(0)->setSize(write, 750, 1100);
        while (control->getDocument()->getPageCount() < COUNT) {
            control->getDocument()->addPage(write, std::make_shared<XojPage>(750, 1100));
        }
    });
    control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);
    // All pictures together would take much more
    ASSERT_GT(COUNT * static_cast<size_t>(miniatureWidth(*control->getDocument()->getPage(0))) * 187 * 4,
              SidebarPreviewPages::MAX_KEPT_BYTES * 3 / 2);
    GtkWidget* own = gtk_window_new();
    gtk_window_set_default_size(GTK_WINDOW(own), 700, 900);
    {
        SidebarPreviewPages previews(control.get());
        int least = 0;
        gtk_widget_measure(previews.getWidget(), GTK_ORIENTATION_HORIZONTAL, -1, &least, nullptr, nullptr, nullptr);
        EXPECT_GT(least, 0) << "measured without pages";
        gtk_window_set_child(GTK_WINDOW(own), previews.getWidget());
        gtk_window_present(GTK_WINDOW(own));
        previews.enableSidebar();
        GtkAdjustment* place = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(
                findWidget(previews.getWidget(), [](GtkWidget* w) { return GTK_IS_SCROLLED_WINDOW(w); })));
        EXPECT_TRUE(waitFor([&] { return gtk_adjustment_get_upper(place) > 2 * gtk_adjustment_get_page_size(place); }));
        size_t most = 0;
        for (double y = 0; y < gtk_adjustment_get_upper(place); y += gtk_adjustment_get_page_size(place)) {
            gtk_adjustment_set_value(place, y);
            waitForFrame(previews.getWidget());
            waitForPictures();
            most = std::max(most, previews.getKeptBytes());
        }
        EXPECT_LE(most, SidebarPreviewPages::MAX_KEPT_BYTES);
        EXPECT_GE(most, SidebarPreviewPages::MAX_KEPT_BYTES * 3 / 4) << "too few pictures were drawn to show anything";
        gtk_window_set_child(GTK_WINDOW(own), nullptr);
    }
    gtk_window_destroy(GTK_WINDOW(own));
    runMainLoop(30);
}

/// Tab comes to the current page, wherever the list has been scrolled to
TEST_F(SidebarManyPagesGtkTest, theKeyboardComesToTheCurrentPage) {
    makeDistinctPages(80);
    goTo(40);
    scrollListTo(0);
    for (const GtkDirectionType direction: {GTK_DIR_TAB_FORWARD, GTK_DIR_TAB_BACKWARD}) {
        gtk_root_set_focus(GTK_ROOT(control->getGtkWindow()), nullptr);
        ASSERT_TRUE(gtk_widget_child_focus(flowBox(), direction));
        GtkWidget* focus = gtk_root_get_focus(GTK_ROOT(control->getGtkWindow()));
        ASSERT_NE(focus, nullptr);
        EXPECT_EQ(numberOn(focus), "41");
    }
}

}  // namespace
