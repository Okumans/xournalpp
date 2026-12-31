/*
 * Xournal++
 *
 * Nobody changes a layer, a page or the pages of a document without its exclusive lock
 *
 * @license GNU GPLv2 or later
 */

#include <future>
#include <memory>
#include <shared_mutex>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/DocumentWrite.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"

#include "DeathTestLocale.h"

namespace {

// Each concept is one change, asked for with whatever `lock...` is: a DocumentWrite, something else, or nothing
template <class... Lock>
concept ChangesElements = requires(Layer& l, ElementPtr e, const Element* old, InsertionOrder many, Lock&&... lock) {
    l.addElement(lock..., std::move(e));
    l.insertElement(lock..., std::move(e), 0);
    l.insertElements(lock..., std::move(many));
    l.removeElement(lock..., old);
    l.removeElementAt(lock..., old, 0);
    l.clearNoFree(lock...);
};
template <class... Lock>
concept AddsAnElement = requires(Layer& l, ElementPtr e, Lock&&... lock) { l.addElement(lock..., std::move(e)); };
template <class... Lock>
concept TakesElements = requires(Layer& l, const Element* e, Lock&&... lock) { l.removeElement(lock..., e); };
template <class... Lock>
concept EmptiesALayer = requires(Layer& l, Lock&&... lock) { l.clearNoFree(lock...); };
template <class... Lock>
concept NamesALayer = requires(Layer& l, Lock&&... lock) { l.setName(lock..., std::string()); };
template <class... Lock>
concept HidesALayer = requires(Layer& l, Lock&&... lock) { l.setVisible(lock..., false); };

template <class... Lock>
concept AddsALayer = requires(XojPage& p, Layer* l, Lock&&... lock) { p.addLayer(lock..., l); };
template <class... Lock>
concept InsertsALayer = requires(XojPage& p, Layer* l, Lock&&... lock) { p.insertLayer(lock..., l, 0); };
template <class... Lock>
concept TakesALayer = requires(XojPage& p, Layer* l, Lock&&... lock) { p.removeLayer(lock..., l); };
template <class... Lock>
concept UsesALayer = requires(XojPage& p, Lock&&... lock) { p.setSelectedLayerId(lock..., 1); };
template <class... Lock>
concept ResizesAPage = requires(XojPage& p, Lock&&... lock) { p.setSize(lock..., 1., 1.); };
template <class... Lock>
concept PaintsAPage = requires(XojPage& p, Lock&&... lock) { p.setBackground(lock..., PageBackground()); };
template <class... Lock>
concept NamesABackground = requires(XojPage& p, Lock&&... lock) { p.setBackgroundName(lock..., std::string()); };

template <class... Lock>
concept AddsAPage = requires(Document& d, const PageRef& p, Lock&&... lock) { d.addPage(lock..., p); };
template <class... Lock>
concept InsertsPages =
        requires(Document& d, const std::vector<PagePlace>& p, Lock&&... lock) { d.insertPages(lock..., p); };
template <class... Lock>
concept DeletesAPage = requires(Document& d, Lock&&... lock) { d.deletePage(lock..., 0); };
template <class... Lock>
concept MovesAPage = requires(Document& d, Lock&&... lock) { d.movePage(lock..., 0, 1); };
template <class... Lock>
concept EmptiesADocument = requires(Document& d, Lock&&... lock) { d.clear(lock...); };

template <class... Lock>
constexpr int changesPossibleWith() {
    return int(AddsAnElement<Lock...>) + int(TakesElements<Lock...>) + int(EmptiesALayer<Lock...>) +
           int(NamesALayer<Lock...>) + int(HidesALayer<Lock...>) + int(AddsALayer<Lock...>) +
           int(InsertsALayer<Lock...>) + int(TakesALayer<Lock...>) + int(UsesALayer<Lock...>) +
           int(ResizesAPage<Lock...>) + int(PaintsAPage<Lock...>) + int(NamesABackground<Lock...>) +
           int(AddsAPage<Lock...>) + int(InsertsPages<Lock...>) + int(DeletesAPage<Lock...>) +
           int(MovesAPage<Lock...>) + int(EmptiesADocument<Lock...>);
}

static_assert(changesPossibleWith<const DocumentWrite&>() == 17, "with the lock they all compile");
static_assert(ChangesElements<const DocumentWrite&>);
static_assert(changesPossibleWith<>() == 0, "without the lock none does");
static_assert(changesPossibleWith<Document&>() == 0, "a document is not turned into its lock on the way");

static_assert(!std::is_copy_constructible_v<DocumentWrite> && !std::is_copy_assignable_v<DocumentWrite>);
static_assert(std::is_nothrow_move_constructible_v<DocumentWrite> && std::is_nothrow_move_assignable_v<DocumentWrite>);
static_assert(std::is_constructible_v<DocumentWrite, Document&> && !std::is_convertible_v<Document&, DocumentWrite>);

static_assert(!std::is_constructible_v<DocumentWrite, const Document&>, "whoever may only read cannot make one");

class DocumentWriteTest: public ::testing::Test {
protected:
    bool otherThread(bool (Document::*tries)()) {
        return std::async(std::launch::async,
                          [&] {
                              const bool got = (doc.*tries)();
                              if (got) {
                                  doc.unlock();
                              }
                              return got;
                          })
                .get();
    }
    bool isFree() { return otherThread(&Document::try_lock); }

    DocumentHandler handler;
    Document doc{&handler};
};
}  // namespace

TEST_F(DocumentWriteTest, holdsTheLockAsLongAsItLives) {
    doc.setShared();
    EXPECT_TRUE(isFree());
    {
        const DocumentWrite write(doc);
        EXPECT_FALSE(isFree());
        EXPECT_EQ(&write.getDocument(), &doc);
    }
    EXPECT_TRUE(isFree());
}

TEST_F(DocumentWriteTest, whoMovesItHandsTheLockOn) {
    auto outer = std::make_unique<DocumentWrite>(doc);
    {
        const DocumentWrite inner(std::move(*outer));
        EXPECT_TRUE(inner.covers(&doc));
        EXPECT_FALSE(outer->covers(&doc)) << "it has nothing left to allow a change with";
        outer.reset();
        EXPECT_FALSE(isFree());
    }
    EXPECT_TRUE(isFree());
}

TEST_F(DocumentWriteTest, locksNothingForADocumentWhichNobodyElseKnows) {
    const auto write = DocumentWrite::unshared(doc);
    EXPECT_TRUE(isFree());
    EXPECT_TRUE(write.covers(&doc));
    doc.addPage(write, std::make_shared<XojPage>(100., 100.));
    EXPECT_EQ(doc.getPageCount(), 1U);
}

TEST_F(DocumentWriteTest, isForOneDocumentAndForWhatIsInNone) {
    Document other(&handler);
    const DocumentWrite write(doc);
    const DocumentWrite otherWrite(other);
    const PageRef page = std::make_shared<XojPage>(100., 100.);
    Layer* layer = page->getLayers()[0];
    EXPECT_EQ(layer->getPage(), page.get());
    EXPECT_EQ(page->getDocument(), nullptr);
    EXPECT_TRUE(write.covers(page->getDocument()) && otherWrite.covers(page->getDocument()));

    doc.addPage(write, page);
    EXPECT_EQ(page->getDocument(), &doc);
    EXPECT_TRUE(write.covers(page->getDocument()));
    EXPECT_FALSE(otherWrite.covers(page->getDocument()));

    page->removeLayer(write, layer);
    EXPECT_EQ(layer->getPage(), nullptr);
    delete layer;

    doc.deletePage(write, 0);
    EXPECT_EQ(page->getDocument(), nullptr);
}

TEST_F(DocumentWriteTest, aPageBelongsToTheDocumentWhichHasItNow) {
    const PageRef page = std::make_shared<XojPage>(100., 100.);
    {
        Document loaded(&handler);
        loaded.addPage(DocumentWrite::unshared(loaded), page);
        doc = loaded;
        ASSERT_EQ(doc.getPageCount(), 1U);
        EXPECT_EQ(doc.getPage(0)->getDocument(), &doc);
    }
    EXPECT_EQ(doc.getPage(0)->getDocument(), &doc) << "the loaded document is gone, not the page";

    const PageRef copy = std::make_shared<XojPage>(*page);
    EXPECT_EQ(copy->getDocument(), nullptr);
    EXPECT_EQ(copy->getLayers()[0]->getPage(), copy.get());

    doc.clear(DocumentWrite(doc));
    EXPECT_EQ(page->getDocument(), nullptr);
}

#ifndef NDEBUG
TEST_F(DocumentWriteTest, debugBuildsStopAtASecondOneAndAtTheWrongOne) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";
    const xoj::test::DeathTestLocale locale;
    EXPECT_DEATH(
            {
                const DocumentWrite first(doc);
                const DocumentWrite second(doc);
            },
            "Assertion failed");
    EXPECT_DEATH(
            {
                Document other(&handler);
                doc.addPage(DocumentWrite(other), std::make_shared<XojPage>(100., 100.));
            },
            "Assertion failed");
    EXPECT_DEATH(
            {
                doc.setShared();
                DocumentWrite::unshared(doc);
            },
            "Assertion failed");
}

TEST_F(DocumentWriteTest, debugBuildsStopAtAReaderWhoWantsToWrite) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";
    const xoj::test::DeathTestLocale locale;
    EXPECT_DEATH(
            {
                std::shared_lock reading(doc);
                const DocumentWrite write(doc);
            },
            "Assertion failed");
    EXPECT_DEATH(
            {
                std::shared_lock reading(doc);
                { std::shared_lock again(doc); }
                const DocumentWrite write(doc);
            },
            "Assertion failed");
    // But not after the reading, or while another document is read
    { std::shared_lock reading(doc); }
    { const DocumentWrite write(doc); }
    Document other(&handler);
    {
        std::shared_lock reading(other);
        const DocumentWrite write(doc);
    }
}
#endif
