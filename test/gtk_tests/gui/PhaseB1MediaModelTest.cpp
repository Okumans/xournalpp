#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gio/gio.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/ClipboardHandler.h"
#include "control/Control.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "model/Document.h"
#include "model/Image.h"
#include "model/ImageCodec.h"
#include "model/PageRef.h"
#include "model/XojPage.h"
#include "util/PathUtil.h"
#include "util/raii/GObjectSPtr.h"
#include "util/serializing/ObjectInputStream.h"

#include "filesystem.h"

namespace {

int drainMainContext(int maxIterations = 200) {
    int count = 0;
    while (count < maxIterations && g_main_context_iteration(nullptr, false)) {
        ++count;
    }
    return count;
}

template <typename Pred>
bool waitForMainLoopCondition(Pred&& pred, int timeoutMs = 2000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        drainMainContext(50);
        if (pred()) {
            return true;
        }
        g_usleep(5'000);
    }
    drainMainContext(50);
    return pred();
}

std::string makeMinimalAnimatedGif() {
    auto make4PxBlock = [](uint8_t c) {
        const uint32_t bits =
                4U | (static_cast<uint32_t>(c) << 3U) | (static_cast<uint32_t>(c) << 6U) | (6U << 9U) | (5U << 12U);
        std::string blk;
        blk.push_back(0x02);
        blk.push_back(0x02);
        blk.push_back(static_cast<char>(bits & 0xFFU));
        blk.push_back(static_cast<char>((bits >> 8U) & 0xFFU));
        blk.push_back(0x00);
        return blk;
    };

    using namespace std::string_view_literals;
    std::string gif;
    gif += "GIF89a"sv;
    gif += "\x02\x00\x02\x00"sv;
    gif.push_back(static_cast<char>(0x80));
    gif.push_back(0x00);
    gif.push_back(0x00);
    gif += "\xFF\x00\x00\x00\x00\xFF"sv;
    gif += "\x21\xFF\x0BNETSCAPE2.0\x03\x01\x00\x00\x00"sv;
    for (uint8_t f = 0; f < 2; ++f) {
        gif += "\x21\xF9\x04\x00\x0A\x00\x00\x00"sv;
        gif += "\x2C\x00\x00\x00\x00\x02\x00\x02\x00\x00"sv;
        gif += make4PxBlock(f);
    }
    gif.push_back(0x3B);
    return gif;
}

class RecordingClipboardListener final: public ClipboardListener {
public:
    void clipboardCutCopyEnabled(bool enabled) override { cutCopyEnabled = enabled; }
    void clipboardPasteEnabled(bool enabled) override { pasteEnabled = enabled; }
    void clipboardPasteText(std::string text) override { texts.push_back(std::move(text)); }
    void clipboardPasteImage(GdkPixbuf* /*img*/) override { ++pixbufCalls; }
    void clipboardPasteImageData(std::string data) override { imageDataPayloads.push_back(std::move(data)); }
    void clipboardPasteXournal(ObjectInputStream& /*in*/) override { ++xournalCalls; }
    void deleteSelection() override { ++deleteCalls; }

    bool cutCopyEnabled = false;
    bool pasteEnabled = false;
    std::vector<std::string> texts;
    std::vector<std::string> imageDataPayloads;
    int pixbufCalls = 0;
    int xournalCalls = 0;
    int deleteCalls = 0;
};

class PhaseB1ClipboardTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        display = gdk_display_get_default();
        if (!display) {
            GTEST_SKIP() << "Requires a default GdkDisplay";
        }
        clipboard = GDK_CLIPBOARD(g_object_new(GDK_TYPE_CLIPBOARD, "display", display, nullptr));
        ASSERT_NE(clipboard, nullptr);
    }

    void TearDown() override {
        if (clipboard) {
            gdk_clipboard_set_content(clipboard, nullptr);
            g_object_unref(clipboard);
            clipboard = nullptr;
            drainMainContext();
        }
    }

    GdkDisplay* display = nullptr;
    GdkClipboard* clipboard = nullptr;
};

TEST_F(PhaseB1ClipboardTest, uriOnlyImagePasteWorksWithoutTextureAndPreservesBytes) {
    const std::string gifBytes = makeMinimalAnimatedGif();
    const fs::path gifPath = Util::getTmpDirSubfolder() / "phaseb1-uri-paste.gif";
    {
        std::ofstream out(gifPath, std::ios::binary);
        out.write(gifBytes.data(), static_cast<std::streamsize>(gifBytes.size()));
    }
    ASSERT_TRUE(fs::exists(gifPath));

    GFile* gfile = g_file_new_for_path(gifPath.c_str());
    GdkFileList* fileList = gdk_file_list_new_from_array(&gfile, 1);
    xoj::util::GObjectSPtr<GdkContentProvider> provider(gdk_content_provider_new_typed(GDK_TYPE_FILE_LIST, fileList),
                                                        xoj::util::adopt);
    g_boxed_free(GDK_TYPE_FILE_LIST, fileList);
    g_object_unref(gfile);

    ASSERT_TRUE(gdk_clipboard_set_content(clipboard, provider.get()));
    drainMainContext();

    auto listener = std::make_unique<RecordingClipboardListener>();
    auto handler = std::make_unique<ClipboardHandler>(listener.get(), clipboard);

    EXPECT_TRUE(listener->pasteEnabled) << "URI-only clipboard without GDK_TYPE_TEXTURE must enable paste";

    ASSERT_TRUE(handler->paste());
    ASSERT_TRUE(waitForMainLoopCondition([&]() { return !listener->imageDataPayloads.empty(); }));
    EXPECT_EQ(listener->imageDataPayloads.front(), gifBytes);
    EXPECT_EQ(listener->pixbufCalls, 0);

    handler.reset();
    listener.reset();
    fs::remove(gifPath);
}

TEST_F(PhaseB1ClipboardTest, texturePasteAvoidsDoublePngEncodeByPassingEncodedBytesDirectly) {
    static constexpr uint8_t rgba[4 * 4 * 4] = {
            255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255,
            255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255,
            255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255,
    };
    GBytes* texBytes = g_bytes_new(rgba, sizeof(rgba));
    xoj::util::GObjectSPtr<GdkTexture> texture(gdk_memory_texture_new(4, 4, GDK_MEMORY_R8G8B8A8, texBytes, 4 * 4),
                                               xoj::util::adopt);
    g_bytes_unref(texBytes);
    xoj::util::GObjectSPtr<GdkContentProvider> provider(gdk_content_provider_new_typed(GDK_TYPE_TEXTURE, texture.get()),
                                                        xoj::util::adopt);

    ASSERT_TRUE(gdk_clipboard_set_content(clipboard, provider.get()));
    drainMainContext();

    auto listener = std::make_unique<RecordingClipboardListener>();
    auto handler = std::make_unique<ClipboardHandler>(listener.get(), clipboard);
    ASSERT_TRUE(listener->pasteEnabled);

    ASSERT_TRUE(handler->paste());
    ASSERT_TRUE(waitForMainLoopCondition([&]() { return !listener->imageDataPayloads.empty(); }));
    EXPECT_EQ(listener->pixbufCalls, 0) << "Texture paste should route directly via clipboardPasteImageData";
    const auto probe = xoj::media::probeEncodedImage(listener->imageDataPayloads.front());
    EXPECT_EQ(probe.format, xoj::media::ImageFormat::Png)
            << "formatName=" << probe.formatName << " mime=" << probe.mimeType
            << " size=" << listener->imageDataPayloads.front().size()
            << " head=" << listener->imageDataPayloads.front().substr(0, 16);
    EXPECT_EQ(probe.width, 4U);
    EXPECT_EQ(probe.height, 4U);
}

TEST_F(PhaseB1ClipboardTest, destroyingHandlerDuringPendingAsyncPasteIsUafSafe) {
    const std::string gifBytes = makeMinimalAnimatedGif();
    const fs::path gifPath = Util::getTmpDirSubfolder() / "phaseb1-uaf-teardown.gif";
    {
        std::ofstream out(gifPath, std::ios::binary);
        out.write(gifBytes.data(), static_cast<std::streamsize>(gifBytes.size()));
    }

    // 1. URI file read teardown
    {
        GFile* gfile = g_file_new_for_path(gifPath.c_str());
        GdkFileList* fileList = gdk_file_list_new_from_array(&gfile, 1);
        xoj::util::GObjectSPtr<GdkContentProvider> provider(
                gdk_content_provider_new_typed(GDK_TYPE_FILE_LIST, fileList), xoj::util::adopt);
        g_boxed_free(GDK_TYPE_FILE_LIST, fileList);
        g_object_unref(gfile);

        ASSERT_TRUE(gdk_clipboard_set_content(clipboard, provider.get()));
        drainMainContext();

        auto listener = std::make_unique<RecordingClipboardListener>();
        auto handler = std::make_unique<ClipboardHandler>(listener.get(), clipboard);
        ASSERT_TRUE(handler->paste());
        // Destroy handler and listener immediately before async callbacks run
        handler.reset();
        listener.reset();
        waitForMainLoopCondition([]() { return false; }, 100);
    }

    // 2. Encoded MIME stream teardown
    {
        GBytes* raw = g_bytes_new(gifBytes.data(), gifBytes.size());
        xoj::util::GObjectSPtr<GdkContentProvider> provider(gdk_content_provider_new_for_bytes("image/gif", raw),
                                                            xoj::util::adopt);
        g_bytes_unref(raw);
        ASSERT_TRUE(gdk_clipboard_set_content(clipboard, provider.get()));
        drainMainContext();

        auto listener = std::make_unique<RecordingClipboardListener>();
        auto handler = std::make_unique<ClipboardHandler>(listener.get(), clipboard);
        ASSERT_TRUE(handler->paste());
        handler.reset();
        listener.reset();
        waitForMainLoopCondition([]() { return false; }, 100);
    }

    // 3. Texture read teardown
    {
        static constexpr uint8_t px[4] = {255, 0, 0, 255};
        GBytes* texBytes = g_bytes_new(px, sizeof(px));
        xoj::util::GObjectSPtr<GdkTexture> texture(gdk_memory_texture_new(1, 1, GDK_MEMORY_R8G8B8A8, texBytes, 4),
                                                   xoj::util::adopt);
        g_bytes_unref(texBytes);
        xoj::util::GObjectSPtr<GdkContentProvider> provider(
                gdk_content_provider_new_typed(GDK_TYPE_TEXTURE, texture.get()), xoj::util::adopt);
        ASSERT_TRUE(gdk_clipboard_set_content(clipboard, provider.get()));
        drainMainContext();

        auto listener = std::make_unique<RecordingClipboardListener>();
        auto handler = std::make_unique<ClipboardHandler>(listener.get(), clipboard);
        ASSERT_TRUE(handler->paste());
        handler.reset();
        listener.reset();
        waitForMainLoopCondition([]() { return false; }, 100);
    }

    fs::remove(gifPath);
}

TEST_F(PhaseB1ClipboardTest, copySingleAnimatedImagePreservesNativeMimeAndFallbackTexture) {
    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

    static int appCounter = 0;
    const std::string appId = "com.github.xournalpp.PhaseB1ClipboardTest.t" + std::to_string(++appCounter);
    GtkApplication* app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
    GError* regErr = nullptr;
    ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, &regErr))
            << (regErr ? regErr->message : "unknown error");

    auto control = std::make_unique<Control>(G_APPLICATION(app), &paths);
    control->getSettings()->setAutosaveEnabled(false);
    auto window = std::make_unique<MainWindow>(&paths, control.get(), app);
    control->initWindow(window.get(), true);
    window->populate(&paths);
    control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    window->show(nullptr);
    drainMainContext();
    control->getZoomControl()->setZoom(1.0);
    control->getScheduler()->start();

    PageRef page = control->getCurrentPage();
    ASSERT_TRUE(page);
    auto* xournal = window->getXournal();
    auto* pageView = xournal->getViewFor(0);
    ASSERT_NE(pageView, nullptr);

    const std::string gifBytes = makeMinimalAnimatedGif();
    auto img = std::make_unique<Image>();
    img->setImage(gifBytes);
    img->setTransformation(xoj::util::Matrix::SCALING(10.0, 10.0));
    auto sel = SelectionFactory::createFromFloatingElement(control.get(), page, page->getSelectedLayer(), pageView,
                                                           std::move(img));

    auto listener = std::make_unique<RecordingClipboardListener>();
    GdkClipboard* winClip = this->clipboard;
    auto handler = std::make_unique<ClipboardHandler>(listener.get(), winClip);
    handler->setSelection(sel.get());
    ASSERT_TRUE(handler->copy());
    drainMainContext();

    GdkContentFormats* formats = gdk_clipboard_get_formats(winClip);
    EXPECT_TRUE(gdk_content_formats_contain_mime_type(formats, "application/xournal"));
    EXPECT_TRUE(gdk_content_formats_contain_mime_type(formats, "image/gif"));
    EXPECT_TRUE(gdk_content_formats_contain_mime_type(formats, "image/png"));
    EXPECT_TRUE(gdk_content_formats_contain_gtype(formats, GDK_TYPE_TEXTURE));

    // Read back image/gif asynchronously (writing happens on the same main loop)
    struct ReadResult {
        bool done = false;
        std::string bytes;
    } readRes;

    const char* mimes[] = {"image/gif", nullptr};
    gdk_clipboard_read_async(
            winClip, mimes, G_PRIORITY_DEFAULT, nullptr,
            +[](GObject* src, GAsyncResult* res, gpointer userData) {
                auto* out = static_cast<ReadResult*>(userData);
                GError* err = nullptr;
                const char* outMime = nullptr;
                GInputStream* stream = gdk_clipboard_read_finish(GDK_CLIPBOARD(src), res, &outMime, &err);
                g_clear_error(&err);
                if (!stream) {
                    out->done = true;
                    return;
                }
                struct Pump {
                    ReadResult* out;
                    GInputStream* stream;
                    static void onChunk(GObject* s, GAsyncResult* r, gpointer data) {
                        auto* p = static_cast<Pump*>(data);
                        GError* e = nullptr;
                        GBytes* b = g_input_stream_read_bytes_finish(G_INPUT_STREAM(s), r, &e);
                        g_clear_error(&e);
                        if (!b || g_bytes_get_size(b) == 0) {
                            if (b) {
                                g_bytes_unref(b);
                            }
                            g_object_unref(p->stream);
                            p->out->done = true;
                            delete p;
                            return;
                        }
                        gsize len = 0;
                        const void* ptr = g_bytes_get_data(b, &len);
                        p->out->bytes.append(static_cast<const char*>(ptr), len);
                        g_bytes_unref(b);
                        g_input_stream_read_bytes_async(p->stream, 4096, G_PRIORITY_DEFAULT, nullptr, onChunk, p);
                    }
                };
                auto* pump = new Pump{out, stream};
                g_input_stream_read_bytes_async(stream, 4096, G_PRIORITY_DEFAULT, nullptr, Pump::onChunk, pump);
            },
            &readRes);

    ASSERT_TRUE(waitForMainLoopCondition([&]() { return readRes.done; }));
    EXPECT_EQ(readRes.bytes, gifBytes);

    handler.reset();
    sel.reset();
    control->clearSelection();
    control->getScheduler()->stop();
    drainMainContext();
    window.reset();
    drainMainContext();
    control.reset();
    g_object_unref(app);
    drainMainContext();
}

/// Builds a tiny valid 4x2 JPEG and optionally injects an EXIF APP1 segment with Orientation = 6 (90° CW).
std::string makeTinyJpeg(bool withExifRotate90) {
    xoj::util::GObjectSPtr<GdkPixbuf> pb(gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 4, 2), xoj::util::adopt);
    gdk_pixbuf_fill(pb.get(), 0xff0000ffU);
    gchar* buf = nullptr;
    gsize len = 0;
    GError* err = nullptr;
    if (!gdk_pixbuf_save_to_buffer(pb.get(), &buf, &len, "jpeg", &err, nullptr)) {
        g_clear_error(&err);
        return {};
    }
    std::string jpg(buf, len);
    g_free(buf);
    if (!withExifRotate90 || jpg.size() < 2) {
        return jpg;
    }
    // Minimal little-endian EXIF APP1 segment with a single IFD0 tag 0x0112 (Orientation) = 6 (Rotate 90 CW)
    static constexpr uint8_t exifApp1[] = {
            0xFF, 0xE1, 0x00, 0x22,              // APP1 marker + length (34 bytes incl. length field)
            'E',  'x',  'i',  'f',  0x00, 0x00,  // Exif header
            'I',  'I',  0x2A, 0x00,              // Little-endian TIFF header
            0x08, 0x00, 0x00, 0x00,              // Offset to IFD0 = 8
            0x01, 0x00,                          // 1 directory entry
            0x12, 0x01,                          // Tag 0x0112 (Orientation)
            0x03, 0x00,                          // Type SHORT (3)
            0x01, 0x00, 0x00, 0x00,              // Count = 1
            0x06, 0x00, 0x00, 0x00,              // Value = 6 (Rotate 90 CW)
            0x00, 0x00, 0x00, 0x00               // Next IFD offset = 0
    };
    std::string out;
    out.reserve(jpg.size() + sizeof(exifApp1));
    out.append(jpg.data(), 2);
    out.append(reinterpret_cast<const char*>(exifApp1), sizeof(exifApp1));
    out.append(jpg.data() + 2, jpg.size() - 2);
    return out;
}

std::string makeTinyPpm() {
    // 4x2 RGB binary PPM (a format GdkPixbuf decodes natively, outside ImageCodec's stored formats)
    std::string ppm = "P6\n4 2\n255\n";
    for (int i = 0; i < 4 * 2; ++i) {
        ppm.push_back(static_cast<char>(0x20));
        ppm.push_back(static_cast<char>(0x80));
        ppm.push_back(static_cast<char>(0xE0));
    }
    return ppm;
}

GtkDropTarget* findDropTarget(GtkWidget* widget) {
    GtkDropTarget* target = nullptr;
    GListModel* ctrls = gtk_widget_observe_controllers(widget);
    for (guint i = 0; i < g_list_model_get_n_items(ctrls); ++i) {
        GObject* c = G_OBJECT(g_list_model_get_item(ctrls, i));
        if (GTK_IS_DROP_TARGET(c)) {
            target = GTK_DROP_TARGET(c);
        }
        g_object_unref(c);
    }
    g_object_unref(ctrls);
    return target;
}

TEST_F(PhaseB1ClipboardTest, droppedImagesPreserveNativeBytesAnimationExifAndConvertUnsupportedToPng) {
    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

    static int appCounter = 100;
    const std::string appId = "com.github.xournalpp.PhaseB1DropTest.t" + std::to_string(++appCounter);
    GtkApplication* app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
    ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));

    auto control = std::make_unique<Control>(G_APPLICATION(app), &paths);
    control->getSettings()->setAutosaveEnabled(false);
    auto window = std::make_unique<MainWindow>(&paths, control.get(), app);
    control->initWindow(window.get(), true);
    window->populate(&paths);
    control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    window->show(nullptr);
    drainMainContext();
    control->getZoomControl()->setZoom(1.0);
    control->getScheduler()->start();

    GtkDropTarget* target = findDropTarget(GTK_WIDGET(control->getGtkWindow()));
    ASSERT_NE(target, nullptr);

    gchar* tmpDir = g_dir_make_tmp("xoj-drop-r9-XXXXXX", nullptr);
    ASSERT_NE(tmpDir, nullptr);
    const fs::path dir(tmpDir);
    g_free(tmpDir);

    auto writeFile = [&](const std::string& name, const std::string& bytes) {
        const fs::path p = dir / name;
        std::ofstream out(p, std::ios::binary);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        return p;
    };

    const std::string jpgBytes = makeTinyJpeg(true);
    ASSERT_FALSE(jpgBytes.empty());
    const std::string gifBytes = makeMinimalAnimatedGif();
    const std::string ppmBytes = makeTinyPpm();

    const fs::path jpgPath = writeFile("exif90.jpg", jpgBytes);
    const fs::path gifPath = writeFile("anim.gif", gifBytes);
    const fs::path ppmPath = writeFile("sample.ppm", ppmBytes);

    auto dropSingleAndFetch = [&](const fs::path& file) -> const Image* {
        control->clearSelectionEndText();
        PageRef page = control->getCurrentPage();
        Layer* layer = page->getSelectedLayer();
        control->getDocument()->lock();
        while (layer->getElementsView().size() > 0) {
            layer->removeElement(layer->getElementsView().back());
        }
        control->getDocument()->unlock();

        GFile* gf = g_file_new_for_path(file.c_str());
        GdkFileList* fl = gdk_file_list_new_from_array(&gf, 1);
        GValue v = G_VALUE_INIT;
        g_value_init(&v, GDK_TYPE_FILE_LIST);
        g_value_take_boxed(&v, fl);
        gboolean accepted = FALSE;
        g_signal_emit_by_name(target, "drop", &v, 10.0, 10.0, &accepted);
        g_value_unset(&v);
        g_object_unref(gf);
        EXPECT_TRUE(accepted);

        waitForMainLoopCondition([&]() {
            return window->getXournal()->getSelection() != nullptr || layer->getElementsView().size() > 0;
        });
        control->clearSelectionEndText();
        drainMainContext();
        if (layer->getElementsView().size() == 0) {
            return nullptr;
        }
        return dynamic_cast<const Image*>(layer->getElementsView().back());
    };

    // 1. Dropped JPEG with EXIF 90° CW keeps raw JPEG bytes AND applies EXIF orientation (4x2 -> 2x4)
    {
        const Image* im = dropSingleAndFetch(jpgPath);
        ASSERT_NE(im, nullptr);
        EXPECT_EQ(im->getRawDataLength(), jpgBytes.size()) << "dropped JPEG must keep its own bytes, not re-encode";
        EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(im->getRawData()), im->getRawDataLength()), jpgBytes);
        const auto sz = im->getNaturalSize();
        EXPECT_DOUBLE_EQ(sz.width, 2.0);
        EXPECT_DOUBLE_EQ(sz.height, 4.0);
    }

    // 2. Dropped animated GIF keeps raw GIF bytes AND stays animated
    {
        const Image* im = dropSingleAndFetch(gifPath);
        ASSERT_NE(im, nullptr);
        EXPECT_EQ(im->getRawDataLength(), gifBytes.size());
        EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(im->getRawData()), im->getRawDataLength()), gifBytes);
        EXPECT_TRUE(im->isAnimated()) << "dropped animated GIF must stay animated";
    }

    // 3. Dropped PPM (unsupported for native storage) still loads and becomes PNG
    {
        const Image* im = dropSingleAndFetch(ppmPath);
        ASSERT_NE(im, nullptr);
        const std::string_view stored(reinterpret_cast<const char*>(im->getRawData()), im->getRawDataLength());
        EXPECT_EQ(xoj::media::probeEncodedImage(stored).format, xoj::media::ImageFormat::Png);
        const auto sz = im->getNaturalSize();
        EXPECT_DOUBLE_EQ(sz.width, 4.0);
        EXPECT_DOUBLE_EQ(sz.height, 2.0);
    }

    // 4. Pasting a copied PPM file via GDK_TYPE_FILE_LIST also converts to PNG via clipboardPasteImage
    {
        GFile* gfile = g_file_new_for_path(ppmPath.c_str());
        GdkFileList* fileList = gdk_file_list_new_from_array(&gfile, 1);
        xoj::util::GObjectSPtr<GdkContentProvider> provider(
                gdk_content_provider_new_typed(GDK_TYPE_FILE_LIST, fileList), xoj::util::adopt);
        g_boxed_free(GDK_TYPE_FILE_LIST, fileList);
        g_object_unref(gfile);

        ASSERT_TRUE(gdk_clipboard_set_content(clipboard, provider.get()));
        drainMainContext();

        auto listener = std::make_unique<RecordingClipboardListener>();
        auto handler = std::make_unique<ClipboardHandler>(listener.get(), clipboard);
        ASSERT_TRUE(handler->paste());
        EXPECT_TRUE(waitForMainLoopCondition([&]() { return listener->pixbufCalls > 0; }))
                << "pasting a copied PPM file should decode via GdkPixbuf and convert to PNG";
        handler.reset();
        listener.reset();
    }

    control->clearSelection();
    control->getScheduler()->stop();
    drainMainContext();
    window.reset();
    drainMainContext();
    control.reset();
    g_object_unref(app);
    drainMainContext();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

std::string makeTinyPng() {
    xoj::util::GObjectSPtr<GdkPixbuf> pb(gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 8, 8), xoj::util::adopt);
    gdk_pixbuf_fill(pb.get(), 0x00ff00ffU);
    gchar* buf = nullptr;
    gsize len = 0;
    GError* err = nullptr;
    if (!gdk_pixbuf_save_to_buffer(pb.get(), &buf, &len, "png", &err, nullptr)) {
        g_clear_error(&err);
        return {};
    }
    std::string png(buf, len);
    g_free(buf);
    return png;
}

std::vector<AdwMessageDialog*> openMessageDialogs(GtkWindow* parent) {
    std::vector<AdwMessageDialog*> res;
    GListModel* toplevels = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(toplevels); ++i) {
        auto* w = GTK_WINDOW(g_list_model_get_item(toplevels, i));
        if (w != parent && ADW_IS_MESSAGE_DIALOG(w) && gtk_widget_get_visible(GTK_WIDGET(w))) {
            res.push_back(ADW_MESSAGE_DIALOG(w));
        }
        g_object_unref(w);
    }
    return res;
}

TEST_F(PhaseB1ClipboardTest, droppingMultipleImagesCascadesPlacementAndShowsOneSummaryForSkipped) {
    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

    static int appCounter = 200;
    const std::string appId = "com.github.xournalpp.PhaseB1MultiDropTest.t" + std::to_string(++appCounter);
    GtkApplication* app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
    ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));

    auto control = std::make_unique<Control>(G_APPLICATION(app), &paths);
    control->getSettings()->setAutosaveEnabled(false);
    auto window = std::make_unique<MainWindow>(&paths, control.get(), app);
    control->initWindow(window.get(), true);
    window->populate(&paths);
    control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    window->show(nullptr);
    drainMainContext();
    control->getZoomControl()->setZoom(1.0);
    control->getScheduler()->start();

    GtkDropTarget* target = findDropTarget(GTK_WIDGET(control->getGtkWindow()));
    ASSERT_NE(target, nullptr);

    gchar* tmpDir = g_dir_make_tmp("xoj-multidrop-r9-XXXXXX", nullptr);
    ASSERT_NE(tmpDir, nullptr);
    const fs::path dir(tmpDir);
    g_free(tmpDir);

    const std::string pngBytes = makeTinyPng();
    ASSERT_FALSE(pngBytes.empty());
    const fs::path okPath = dir / "ok.png";
    {
        std::ofstream out(okPath, std::ios::binary);
        out.write(pngBytes.data(), static_cast<std::streamsize>(pngBytes.size()));
    }
    const fs::path badTextPath = dir / "bad.png";
    {
        std::ofstream out(badTextPath, std::ios::binary);
        out << "not a real png image";
    }
    const fs::path corruptPngPath = dir / "corrupt.png";
    {
        std::ofstream out(corruptPngPath, std::ios::binary);
        out.write("\x89PNG\r\n\x1A\n\x00\x00\x00\x0DIHDRgarbage", 23);
    }

    auto clearPageAndDialogs = [&]() {
        for (AdwMessageDialog* dlg: openMessageDialogs(control->getGtkWindow())) {
            gtk_window_destroy(GTK_WINDOW(dlg));
        }
        drainMainContext();
        control->clearSelectionEndText();
        PageRef page = control->getCurrentPage();
        Layer* layer = page->getSelectedLayer();
        control->getDocument()->lock();
        while (layer->getElementsView().size() > 0) {
            layer->removeElement(layer->getElementsView().back());
        }
        control->getDocument()->unlock();
    };

    auto dropFiles = [&](const std::vector<fs::path>& filePaths) {
        std::vector<GFile*> gfiles;
        gfiles.reserve(filePaths.size());
        for (const auto& p: filePaths) {
            gfiles.push_back(g_file_new_for_path(p.c_str()));
        }
        GdkFileList* fl = gdk_file_list_new_from_array(gfiles.data(), static_cast<int>(gfiles.size()));
        GValue v = G_VALUE_INIT;
        g_value_init(&v, GDK_TYPE_FILE_LIST);
        g_value_take_boxed(&v, fl);
        gboolean accepted = FALSE;
        g_signal_emit_by_name(target, "drop", &v, 10.0, 10.0, &accepted);
        g_value_unset(&v);
        for (GFile* gf: gfiles) {
            g_object_unref(gf);
        }
        EXPECT_TRUE(accepted);
    };

    // 1. Dropping 5 valid images inserts all 5 (limit raised above 3), cascaded so none covers another, no warning
    {
        clearPageAndDialogs();
        dropFiles({okPath, okPath, okPath, okPath, okPath});
        PageRef page = control->getCurrentPage();
        Layer* layer = page->getSelectedLayer();
        ASSERT_TRUE(waitForMainLoopCondition([&]() {
            const size_t n = layer->getElementsView().size() + (window->getXournal()->getSelection() ? 1u : 0u);
            return n == 5u;
        }));
        control->clearSelectionEndText();
        drainMainContext();
        ASSERT_EQ(layer->getElementsView().size(), 5u);

        std::vector<xoj::util::Point<double>> origins;
        for (const Element* e: layer->getElementsView()) {
            const auto box = e->getBoundingBox();
            for (const auto& prev: origins) {
                EXPECT_GT(std::hypot(box.x - prev.x, box.y - prev.y), 1.0)
                        << "dropped pictures must not cover each other at (" << box.x << "," << box.y << ")";
            }
            origins.push_back({box.x, box.y});
        }
        EXPECT_TRUE(openMessageDialogs(control->getGtkWindow()).empty());
    }

    // 2. Dropping a mixed batch (22 files: 2 damaged + 18 valid + 2 over the limit of 20)
    //    inserts the 18 valid ones and shows ONE summary dialog naming both damaged and too-many skips.
    {
        clearPageAndDialogs();
        std::vector<fs::path> batch;
        batch.push_back(badTextPath);
        batch.push_back(corruptPngPath);
        for (int i = 0; i < 20; ++i) {
            batch.push_back(okPath);
        }
        dropFiles(batch);

        PageRef page = control->getCurrentPage();
        Layer* layer = page->getSelectedLayer();
        ASSERT_TRUE(waitForMainLoopCondition([&]() { return !openMessageDialogs(control->getGtkWindow()).empty(); }));
        control->clearSelectionEndText();
        drainMainContext();
        EXPECT_EQ(layer->getElementsView().size(), 18u);

        const auto dialogs = openMessageDialogs(control->getGtkWindow());
        ASSERT_EQ(dialogs.size(), 1u) << "must show exactly ONE summary dialog, not one per file";
        const char* body = adw_message_dialog_get_body(dialogs[0]);
        ASSERT_NE(body, nullptr);
        const std::string bodyStr(body);
        EXPECT_NE(bodyStr.find("2"), std::string::npos) << bodyStr;
        EXPECT_NE(bodyStr.find("20"), std::string::npos) << bodyStr;
    }

    // 3. Dropping a file larger than 64 MiB together with a valid image inserts the valid one and reports too large
    {
        clearPageAndDialogs();
        const fs::path bigPath = dir / "too-big.png";
        {
            std::ofstream out(bigPath, std::ios::binary);
            out.seekp(static_cast<std::streamoff>(65UL * 1024UL * 1024UL) - 1);
            out.put('\0');
        }
        dropFiles({okPath, bigPath, badTextPath});

        PageRef page = control->getCurrentPage();
        Layer* layer = page->getSelectedLayer();
        ASSERT_TRUE(
                waitForMainLoopCondition([&]() { return !openMessageDialogs(control->getGtkWindow()).empty(); }, 5000));
        control->clearSelectionEndText();
        drainMainContext();
        EXPECT_EQ(layer->getElementsView().size(), 1u);

        const auto dialogs = openMessageDialogs(control->getGtkWindow());
        ASSERT_EQ(dialogs.size(), 1u);
        const char* body = adw_message_dialog_get_body(dialogs[0]);
        ASSERT_NE(body, nullptr);
        const std::string bodyStr(body);
        EXPECT_NE(bodyStr.find("64"), std::string::npos) << bodyStr;
        EXPECT_NE(bodyStr.find("image"), std::string::npos) << bodyStr;
    }

    clearPageAndDialogs();
    control->getScheduler()->stop();
    drainMainContext();
    window.reset();
    drainMainContext();
    control.reset();
    g_object_unref(app);
    drainMainContext();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

}  // namespace
