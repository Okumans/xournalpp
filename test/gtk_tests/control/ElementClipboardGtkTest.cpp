/*
 * Xournal++
 *
 * Copy and paste of an element of every kind with all its properties, through the clipboard of the display: what comes
 * back, what a clipboard which is broken or cut off does, and undo and redo of a paste.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../../unit_tests/control/AllElementKinds.h"
#include "control/ClipboardController.h"
#include "control/ClipboardHandler.h"
#include "control/UndoRedoController.h"
#include "control/tools/EditSelection.h"
#include "model/LinkTarget.h"
#include "model/Shape.h"
#include "model/Text.h"
#include "model/kinds/ElementKind.h"
#include "undo/UndoRedoHandler.h"
#include "model/PageType.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "ToolFixture.h"
#include "config-test.h"
#include "config.h"

namespace {

constexpr const char* MIME = "application/xournal";

class ElementClipboardGtk: public ::testing::Test, protected ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        std::ofstream(recordingFile(), std::ios::binary) << "not really a recording";
    }
    void TearDown() override {
        if (control) {
            closeDialogs();
            tearDown();
            fs::remove(recordingFile());
        }
    }

    static fs::path recordingFile() {
        return fs::path(g_get_tmp_dir()) / ("xoj-clipboard-" + std::to_string(getpid()) + ".ogg");
    }

    void fill(bool withRecording = true, bool pageLink = true) {
        xoj::test::AllKindsOptions options;
        if (pageLink) {
            options.page = page->getId();
        }
        if (withRecording) {
            options.recording = AudioAttachment::fromFile(u8"take.ogg", recordingFile());
        }
        auto elements = xoj::test::allElementKinds(options);
        edit([&](const DocumentWrite& write) {
            for (auto& e: elements) {
                page->getSelectedLayer()->addElement(write, std::move(e));
            }
            // The arrows follow their targets, as after every change
            xoj::shape::rerouteBindings(*page->getSelectedLayer(),
                                        xoj::shape::LayerBindingTargets(*page->getSelectedLayer()));
        });
        page->firePageChanged();
        pump();
    }

    std::vector<const Element*> elements() const {
        std::vector<const Element*> result;
        for (const Element* e: page->getSelectedLayer()->getElementsView()) {
            result.push_back(e);
        }
        return result;
    }

    void select(const std::vector<const Element*>& wanted) {
        InsertionOrderRef refs;
        Element::Index pos = 0;
        for (const Element* e: page->getSelectedLayer()->getElementsView()) {
            if (std::find(wanted.begin(), wanted.end(), e) != wanted.end()) {
                refs.emplace_back(e, pos);
            }
            ++pos;
        }
        xournal->setSelection(
                SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, view, std::move(refs))
                        .release());
        pump();
    }

    GdkClipboard* clipboard() const { return gtk_widget_get_clipboard(xournal->getWidget()); }

    /// Pumps until `done` or two seconds are over
    template <class Done>
    void waitFor(Done done) {
        for (int i = 0; i < 400 && !done(); ++i) {
            pump();
            g_usleep(5000);
        }
        pump();
    }

    /// Edit > Paste, and waits until the elements are there
    void pasteAndWait(size_t expected) {
        control->clearSelectionEndText();
        control->paste();
        waitFor([&] { return elements().size() >= expected || !dialogs().empty(); });
    }

    /// What Edit > Copy puts into the clipboard, without the display
    std::string bytesOfSelection() {
        ObjectOutputStream out(new BinObjectEncoding());
        out.writeString(PROJECT_STRING);
        xournal->getSelection()->serialize(out);
        GString* data = out.stealData();
        std::string result(data->str, data->len);
        g_string_free(data, true);
        return result;
    }

    void offer(const std::string& data) {
        GBytes* bytes = g_bytes_new(data.data(), data.size());
        GdkContentProvider* provider = gdk_content_provider_new_for_bytes(MIME, bytes);
        g_bytes_unref(bytes);
        gdk_clipboard_set_content(clipboard(), provider);
        g_object_unref(provider);
        pump();
    }

    /// The paste of these bytes, as it happens once they have arrived
    void pasteBytes(const std::string& data) {
        ObjectInputStream in;
        if (in.read(data.data(), data.size())) {
            control->getClipboardController().clipboardPasteXournal(in);
        }
        pump();
    }

    static std::vector<GtkWindow*> dialogs() {
        std::vector<GtkWindow*> result;
        GList* windows = gtk_window_list_toplevels();
        for (GList* l = windows; l; l = l->next) {
            if (ADW_IS_MESSAGE_DIALOG(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
                result.push_back(GTK_WINDOW(l->data));
            }
        }
        g_list_free(windows);
        return result;
    }
    static std::string messages() {
        std::string out;
        for (GtkWindow* w: dialogs()) {
            out += adw_message_dialog_get_heading(ADW_MESSAGE_DIALOG(w));
            if (const char* body = adw_message_dialog_get_body(ADW_MESSAGE_DIALOG(w))) {
                out += body;
            }
        }
        return out;
    }
    static void closeDialogs() {
        for (GtkWindow* w: dialogs()) {
            gtk_window_destroy(w);
        }
        pump();
    }

    /// Everything about `b` which a paste keeps is as in `a`, which lies `dx`, `dy` further left and up
    static void expectPasted(const Element& a, const Element& b, double dx, double dy, bool links = true) {
        namespace kinds = xoj::kinds;
        SCOPED_TRACE(std::string(kinds::kindOf(a).id()) + " at " + std::to_string(a.getBoundingBox().x));
        ASSERT_EQ(a.getType(), b.getType());
        EXPECT_EQ(uint32_t(a.getColor()), uint32_t(b.getColor()));
        EXPECT_EQ(a.getExtras().get(), b.getExtras().get());
        ASSERT_EQ(!!a.getLink() && links, !!b.getLink());
        if (b.getLink()) {
            EXPECT_EQ(a.getLink()->toClipboardText(), b.getLink()->toClipboardText());
        }
        EXPECT_NEAR(a.getBoundingBox().x + dx, b.getBoundingBox().x, 1e-6);
        EXPECT_NEAR(a.getBoundingBox().y + dy, b.getBoundingBox().y, 1e-6);
        EXPECT_NEAR(a.getBoundingBox().width, b.getBoundingBox().width, 1e-6);
        EXPECT_NEAR(a.getBoundingBox().height, b.getBoundingBox().height, 1e-6);
        for (const auto& p: kinds::kindOf(a).properties()) {
            if (p.applies && !p.applies(a)) {
                continue;
            }
            const auto before = p.get(a);
            const auto after = p.get(b);
            if (const auto* points = std::get_if<std::vector<Point>>(&before)) {
                const auto& moved = std::get<std::vector<Point>>(after);
                ASSERT_EQ(points->size(), moved.size()) << p.name;
                for (size_t i = 0; i < points->size(); ++i) {
                    EXPECT_NEAR((*points)[i].x + dx, moved[i].x, 1e-6) << p.name << i;
                    EXPECT_NEAR((*points)[i].y + dy, moved[i].y, 1e-6) << p.name << i;
                    EXPECT_EQ((*points)[i].z, moved[i].z) << p.name << i;
                }
            } else if (links) {
                EXPECT_TRUE(before == after) << p.name;
            }
        }
        if (const auto* audio = dynamic_cast<const AudioContent*>(&a)) {
            const auto& other = dynamic_cast<const AudioContent&>(b);
            EXPECT_EQ(audio->getTimestamp(), other.getTimestamp());
            EXPECT_EQ(audio->getAudioFilename(), other.getAudioFilename());
            ASSERT_EQ(!!audio->getAudioAttachment(), !!other.getAudioAttachment());
            if (other.getAudioAttachment()) {
                EXPECT_EQ(audio->getAudioAttachment()->getData(), other.getAudioAttachment()->getData());
            }
        }
        if (const auto* text = dynamic_cast<const Text*>(&a)) {
            const auto& other = dynamic_cast<const Text&>(b);
            EXPECT_EQ(text->getText(), other.getText());
            EXPECT_EQ(text->getWrap(), other.getWrap());
            EXPECT_EQ(text->getJustify(), other.getJustify());
            if (links) {
                EXPECT_EQ(text->serializeStyleRuns(), other.serializeStyleRuns());
            }
        }
        if (const auto* shape = dynamic_cast<const Shape*>(&a)) {
            const auto& other = dynamic_cast<const Shape&>(b);
            EXPECT_EQ(shape->getKind(), other.getKind());
            EXPECT_TRUE(shape->getStyle() == other.getStyle());
            EXPECT_EQ(shape->getFrame().angle, other.getFrame().angle);
            ASSERT_EQ(!!shape->getLabel(), !!other.getLabel());
            if (shape->getLabel()) {
                EXPECT_EQ(shape->getLabel()->getText(), other.getLabel()->getText());
                EXPECT_EQ(shape->getLabel()->serializeStyleRuns(), other.getLabel()->serializeStyleRuns());
                EXPECT_EQ(shape->getLabel()->getAlign(), other.getLabel()->getAlign());
                EXPECT_EQ(shape->getLabel()->getExtras().get(), other.getLabel()->getExtras().get());
            }
        }
        if (const auto* image = dynamic_cast<const Image*>(&a)) {
            const auto& other = dynamic_cast<const Image&>(b);
            EXPECT_EQ(*image->getSharedData(), *other.getSharedData());
            EXPECT_EQ(image->getNaturalSize().width, other.getNaturalSize().width);
            EXPECT_EQ(image->getTransformation().xx, other.getTransformation().xx);
            EXPECT_EQ(image->getTransformation().yx, other.getTransformation().yx);
        }
        if (const auto* tex = dynamic_cast<const TexImage*>(&a)) {
            const auto& other = dynamic_cast<const TexImage&>(b);
            EXPECT_EQ(tex->getText(), other.getText());
            EXPECT_EQ(tex->getBinaryData(), other.getBinaryData());
            EXPECT_EQ(tex->getTransformation().xy, other.getTransformation().xy);
        }
    }

    /// The bindings of the arrows among `pasted` lead to the pasted elements, as those of `originals` to the originals
    static void expectSameBindings(const std::vector<const Element*>& originals,
                                   const std::vector<const Element*>& pasted) {
        ASSERT_EQ(originals.size(), pasted.size());
        const auto indexOf = [](const std::vector<const Element*>& all, ShapeId id) -> size_t {
            for (size_t i = 0; i < all.size(); ++i) {
                if (all[i]->getBindingId() == id) {
                    return i;
                }
            }
            return npos;
        };
        for (size_t i = 0; i < originals.size(); ++i) {
            const auto* shape = dynamic_cast<const Shape*>(originals[i]);
            if (!shape || shape->isClosed()) {
                continue;
            }
            const auto& copy = dynamic_cast<const Shape&>(*pasted[i]);
            for (const ShapeEnd end: {ShapeEnd::Start, ShapeEnd::End}) {
                const auto& was = shape->getBinding(end);
                const auto& is = copy.getBinding(end);
                const size_t target = was.target ? indexOf(originals, was.target) : npos;
                if (target == npos) {
                    EXPECT_EQ(is.target, ShapeId{0}) << i;
                } else {
                    EXPECT_EQ(indexOf(pasted, is.target), target) << i;
                    EXPECT_NE(is.target, was.target) << i;
                    EXPECT_TRUE(is.anchor == was.anchor) << i;
                }
            }
        }
    }
};

/// Waits for the bytes which the clipboard would hand to another program
std::string clipboardPng(GdkClipboard* clipboard) {
    GdkContentProvider* provider = gdk_clipboard_get_content(clipboard);
    if (!provider) {
        return {};
    }
    GOutputStream* out = g_memory_output_stream_new_resizable();
    bool done = false;
    gdk_content_provider_write_mime_type_async(
            provider, "image/png", out, G_PRIORITY_DEFAULT, nullptr,
            +[](GObject* source, GAsyncResult* result, gpointer flag) {
                gdk_content_provider_write_mime_type_finish(GDK_CONTENT_PROVIDER(source), result, nullptr);
                *static_cast<bool*>(flag) = true;
            },
            &done);
    for (int i = 0; i < 400 && !done; ++i) {
        g_main_context_iteration(nullptr, false);
        g_usleep(5000);
    }
    g_output_stream_close(out, nullptr, nullptr);
    auto* memory = G_MEMORY_OUTPUT_STREAM(out);
    std::string png(static_cast<const char*>(g_memory_output_stream_get_data(memory)),
                    g_memory_output_stream_get_data_size(memory));
    g_object_unref(out);
    return png;
}

/// On a dark page a highlighter lightens what is under it: white writing stays white, in the picture for other
/// programs too
TEST_F(ElementClipboardGtk, thePictureOfACopyFromADarkPageHighlightsAsThePageShowsIt) {
    edit([&](const DocumentWrite& write) {
        page->setBackgroundType(write, PageType(PageType::PLAIN));  // The fixture opens a PDF
        page->setBackgroundColor(write, Color(0xff101010U));
        auto line = [&](StrokeTool tool, Color color, double width, Point from, Point to) {
            auto s = std::make_unique<Stroke>();
            s->setToolType(tool);
            s->setColor(color);
            s->setWidth(width);
            s->addPoint(from);
            s->addPoint(to);
            page->getSelectedLayer()->addElement(write, std::move(s));
        };
        line(StrokeTool::PEN, Color(0xffffffffU), 20, Point(100, 150), Point(200, 150));
        line(StrokeTool::HIGHLIGHTER, Color(0xffffff00U), 20, Point(150, 100), Point(150, 200));
    });
    page->firePageChanged();
    pump();
    select(elements());
    control->copy();
    pump();

    const std::string png = clipboardPng(clipboard());
    ASSERT_FALSE(png.empty());
    GBytes* bytes = g_bytes_new(png.data(), png.size());
    GdkTexture* texture = gdk_texture_new_from_bytes(bytes, nullptr);
    g_bytes_unref(bytes);
    ASSERT_TRUE(texture);
    const int width = gdk_texture_get_width(texture);
    const int height = gdk_texture_get_height(texture);
    std::vector<guint32> pixels(static_cast<size_t>(width) * height);
    gdk_texture_download(texture, reinterpret_cast<guchar*>(pixels.data()), static_cast<gsize>(width) * 4);
    g_object_unref(texture);

    // The lines cross in the middle of the picture
    const guint32 crossing = pixels[static_cast<size_t>(height / 2) * width + width / 2];
    EXPECT_EQ(crossing >> 24, 0xffU);
    EXPECT_GT(crossing & 0xffU, 230U) << "the white line is tinted as on a light page: " << std::hex << crossing;
    // Above it there is the highlighter alone
    const guint32 alone = pixels[static_cast<size_t>(height / 4) * width + width / 2];
    EXPECT_GT(alone >> 24, 80U) << std::hex << alone;
}

}  // namespace

TEST_F(ElementClipboardGtk, everyKindComesBackWithAllItHas) {
    fill();
    const auto originals = elements();
    select(originals);
    control->copy();
    pasteAndWait(2 * originals.size());
    ASSERT_EQ(elements().size(), 2 * originals.size());
    EXPECT_EQ(messages(), "");

    const auto all = elements();
    const std::vector<const Element*> pasted(all.begin() + static_cast<long>(originals.size()), all.end());
    const double dx = pasted[0]->getBoundingBox().x - originals[0]->getBoundingBox().x;
    const double dy = pasted[0]->getBoundingBox().y - originals[0]->getBoundingBox().y;
    for (size_t i = 0; i < originals.size(); ++i) {
        expectPasted(*originals[i], *pasted[i], dx, dy);
    }
    expectSameBindings(originals, pasted);
    ASSERT_NE(xournal->getSelection(), nullptr);
    EXPECT_EQ(xournal->getSelection()->getElementsView().size(), originals.size());
}

TEST_F(ElementClipboardGtk, pasteIntoAnotherDocumentDropsLinksToPages) {
    fill(false);
    const auto originals = elements();
    select(originals);
    const std::string data = bytesOfSelection();
    control->clearSelectionEndText();
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    pump();
    view = xournal->getViewFor(0);
    page = control->getDocument()->getPage(0);
    pasteBytes(data);
    ASSERT_EQ(elements().size(), originals.size());

    for (const Element* e: elements()) {
        if (const auto* text = dynamic_cast<const Text*>(e)) {
            // The page stays behind, the address comes along
            EXPECT_EQ(text->serializeStyleRuns().find("page:"), std::string::npos);
        }
    }
    const auto* stroke = elements()[0];
    ASSERT_TRUE(stroke->getLink());
    EXPECT_NE(stroke->getLink()->toClipboardText(), "");
    EXPECT_FALSE(stroke->getExtras().empty());
}

TEST_F(ElementClipboardGtk, undoAndRedoOfAPaste) {
    fill();
    const auto originals = elements();
    select(originals);
    control->copy();
    control->getUndoRedoHandler()->clearContents();
    pasteAndWait(2 * originals.size());
    const auto pasted = elements();
    ASSERT_EQ(pasted.size(), 2 * originals.size());

    control->clearSelectionEndText();
    UndoRedoController::undo(control.get());
    pump();
    EXPECT_EQ(elements(), originals);
    UndoRedoController::redo(control.get());
    pump();
    EXPECT_EQ(elements(), pasted);
}

/// The clipboard of the version before the formats of the kinds: what it wrote is read
TEST_F(ElementClipboardGtk, readsTheBytesOfTheVersionBefore) {
    std::ifstream in(fs::path(GET_TESTFILE(u8"element-formats/clipboard.bin")), std::ios::binary);
    const std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    ASSERT_FALSE(data.empty());
    pasteBytes(data);
    EXPECT_EQ(elements().size(), xoj::test::allElementKinds().size());
    EXPECT_EQ(messages(), "");

    fill(false, false);
    const auto all = elements();
    const auto count = all.size() / 2;
    const std::vector<const Element*> pasted(all.begin(), all.begin() + static_cast<long>(count));
    const std::vector<const Element*> originals(all.begin() + static_cast<long>(count), all.end());
    const double dx = pasted[0]->getBoundingBox().x - originals[0]->getBoundingBox().x;
    const double dy = pasted[0]->getBoundingBox().y - originals[0]->getBoundingBox().y;
    for (size_t i = 0; i < count; ++i) {
        expectPasted(*originals[i], *pasted[i], dx, dy);
    }
}

TEST_F(ElementClipboardGtk, brokenClipboardPastesNothingAndSaysSo) {
    fill(false);
    select(elements());
    const std::string data = bytesOfSelection();
    control->clearSelectionEndText();
    const size_t before = elements().size();
    control->getUndoRedoHandler()->clearContents();

    std::string flipped = data;
    flipped[flipped.size() / 2] = static_cast<char>(flipped[flipped.size() / 2] ^ 0x55);
    for (const std::string& broken: {std::string("this is no clipboard of ours"), data.substr(0, data.size() / 2),
                                     data.substr(0, data.size() - 1), data.substr(0, 30), std::string(1, '\0')}) {
        SCOPED_TRACE(broken.size());
        closeDialogs();
        offer(broken);
        control->paste();
        waitFor([&] { return !dialogs().empty(); });
        EXPECT_NE(messages(), "");
        EXPECT_EQ(elements().size(), before);
        EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
    }
}

/// The numbers which say where the selection was: the elements are placed by them
TEST_F(ElementClipboardGtk, aDamagedPositionOfTheSelectionPastesNothing) {
    fill(false);
    select(elements());
    const std::string data = bytesOfSelection();
    control->clearSelectionEndText();
    const size_t before = elements().size();
    control->getUndoRedoHandler()->clearContents();

    // The frame, the box it snaps with and the angle; then the two boxes the elements were written in
    std::vector<size_t> numbers;
    for (size_t at = data.find("_d", data.find("EditSelection")); at != std::string::npos && numbers.size() < 17;
         at = data.find("_d", at + 2 + sizeof(double))) {
        numbers.push_back(at + 2);
    }
    ASSERT_EQ(numbers.size(), 17u);

    for (size_t n = 0; n < numbers.size(); ++n) {
        for (const double value: {std::nan(""), static_cast<double>(INFINITY), 1e100}) {
            if (n == 8 && value == 1e100) {
                continue;  // An angle: any finite one is one
            }
            SCOPED_TRACE("number " + std::to_string(n) + ": " + std::to_string(value).substr(0, 8));
            std::string damaged = data;
            std::memcpy(damaged.data() + numbers[n], &value, sizeof(value));
            closeDialogs();
            pasteBytes(damaged);
            EXPECT_NE(messages(), "");
            ASSERT_EQ(elements().size(), before);
            ASSERT_FALSE(control->getUndoRedoHandler()->canUndo());
        }
    }
}

/// Every length the data can be cut off at, and bytes which are wrong: nothing happens, or elements are pasted
TEST_F(ElementClipboardGtk, noCutAndNoWrongByteCrashes) {
    fill(false);
    select(elements());
    const std::string data = bytesOfSelection();
    control->clearSelectionEndText();
    const size_t before = elements().size();
    control->getUndoRedoHandler()->clearContents();

    for (size_t length = 0; length < data.size(); length += 7) {
        pasteBytes(data.substr(0, length));
        closeDialogs();
        ASSERT_EQ(elements().size(), before) << length;
    }
    for (size_t at = 0; at < data.size(); at += 13) {
        std::string wrong = data;
        wrong[at] = static_cast<char>(wrong[at] ^ 0xa5);
        pasteBytes(wrong);
        closeDialogs();
        control->clearSelectionEndText();
        while (control->getUndoRedoHandler()->canUndo()) {
            UndoRedoController::undo(control.get());
        }
        pump();
        ASSERT_EQ(elements().size(), before) << at;
    }
}

/// As from a later version with a kind of its own: each name a paste knows is made unknown in turn
TEST_F(ElementClipboardGtk, anUnknownElementIsLeftOutAndSaidSo) {
    fill(false);
    const size_t count = elements().size();
    select(elements());
    const std::string data = bytesOfSelection();
    control->clearSelectionEndText();

    for (const std::string name: {"Stroke", "Text", "Image", "TexImage", "Link", "Shape"}) {
        SCOPED_TRACE(name);
        // The start of an element: an object and its name
        std::string start = "_{_s";
        const size_t length = name.size();
        start.append(reinterpret_cast<const char*>(&length), sizeof(length));
        const size_t at = data.find(start + name);
        ASSERT_NE(at, std::string::npos);
        std::string other = data;
        const std::string unknown(name.size(), 'q');
        other.replace(at + start.size(), name.size(), unknown);

        closeDialogs();
        control->getUndoRedoHandler()->clearContents();
        pasteBytes(other);
        EXPECT_NE(messages().find(unknown), std::string::npos) << messages();
        EXPECT_EQ(elements().size(), 2 * count - 1);
        control->clearSelectionEndText();
        UndoRedoController::undo(control.get());
        pump();
        ASSERT_EQ(elements().size(), count);
    }
}

TEST_F(ElementClipboardGtk, onlyUnknownElementsPasteNothing) {
    addStroke(100);
    select(elements());
    std::string data = bytesOfSelection();
    control->clearSelectionEndText();
    control->getUndoRedoHandler()->clearContents();
    const size_t at = data.find("Stroke");
    ASSERT_NE(at, std::string::npos);
    data.replace(at, 6, "Sticky");

    pasteBytes(data);
    EXPECT_NE(messages(), "");
    EXPECT_EQ(elements().size(), 1U);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}
