# Xournal++ interactive E2E suite

Real-input end-to-end tests: every pointer / keyboard event goes through
`xopp-inject` (zwlr_virtual_pointer_v1 + zwp_virtual_keyboard_v1) into a private headless `cage`
compositor, i.e. the full path compositor -> wl_pointer/wl_keyboard -> GDK -> GtkEventController/Gesture ->
Xournal++ handlers. Assertions use the saved `.xopp` (gunzip + XML), `grim` screenshots and pixel probes.

    scripts/e2e/run-e2e.sh <build-dir> [scenario-regex] [--no-video] [--out DIR] [--allow-fail] [--list]
    cmake -DENABLE_E2E=ON ... && ctest --test-dir <build-dir> -L e2e --output-on-failure

* Isolation: private session bus (no service activation), private `XDG_*`/`HOME`, `GSETTINGS_BACKEND=memory`,
  `GTK_USE_PORTAL=0`; the user's desktop session and settings are never touched.
* Requires: cage, grim, ffmpeg, dbus-daemon, wayland-scanner, cc, wayland-client + xkbcommon dev files,
  python3 with numpy (pdfinfo/pdftoppm optional). Missing tools -> exit 77 (ctest SKIPPED).
* Layout assumptions: 1280x720 output, explicit "Portrait" toolbar for coordinate-based scenarios, fixture page 800x480 pt shown at 1:1.
  Toolbar / menu coordinates are in `e2elib.TB`, `DD`, `MENU`.
* Output: `<build>/e2e-artifacts/{index.html,results.json,summary.txt,e2e.mp4,e2e.gif,shots/}`.
* Status: PASS / FAIL (an application behaviour check failed) / ERROR (harness or infrastructure problem).
