"""
Xournal++ interactive end-to-end harness (stdlib + numpy).

Everything the application sees arrives through the *real* input path:

    xopp-inject (zwlr_virtual_pointer_v1 / zwp_virtual_keyboard_v1)
      -> wlroots compositor (cage, headless backend)
      -> wl_pointer / wl_keyboard events on the app's surface
      -> GDK Wayland backend -> GdkEvent -> GtkEventController / GtkGesture
      -> Xournal++ InputContext / handlers

Assertions are made on (i) the saved .xopp file, (ii) pixels grabbed with grim from the compositor and
(iii) read-only GAction state exported by the app over a private D-Bus session bus.
"""
from __future__ import annotations

import gzip
import hashlib
import json
import os
import re
import shutil
import signal
import socket
import struct
import subprocess
import tempfile
import threading
import time
import traceback
import xml.etree.ElementTree as ET
import zlib
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

SCREEN_W, SCREEN_H = 1280, 720
# The libadwaita header bar (title + primary menu) sits above everything. Legacy scenarios pin the classic menubar and
# the "Portrait" toolbar layout below it (LEGACY_CHROME), so their calibrated chrome coordinates shift down by this.
HEADER_H = 40
LEGACY_CHROME = {"menubarVisible": "true", "headerBarMigrated": "true", "selectedToolbar": "Portrait",
                 "keyboardLayoutMigrated": "true",
                 "defaultViewModeAttributes": "showMenubar,showToolbar"}
# Pass as settings to start/launch to get the shipped defaults instead (header bar only, default layout).
FRESH_CHROME = {k: None for k in LEGACY_CHROME}


def chrome_y(y):
    """Calibrated y of a top-chrome control -> on-screen y. The bottom bar does not move."""
    return y + HEADER_H if y < SCREEN_H // 2 else y
APP_ID = "com.github.xournalpp.xournalpp"
APP_PATH = "/com/github/xournalpp/xournalpp"
WIN_PATH = APP_PATH + "/window/1"



# ----------------------------------------------------------------------------------------------------------------
# UI geometry of the Portrait toolbar fixture at 1280x720 (cage headless output). The layout is deterministic in this
# environment; dropdown popover items are listed relative to the screen. Calibrated from screenshots.
# ----------------------------------------------------------------------------------------------------------------
TB = {
    "save": (21, 47), "new": (57, 47), "open": (93, 47), "export_pdf": (136, 47), "print": (172, 47),
    "cut": (214, 47), "copy": (251, 47), "paste": (287, 47), "undo": (330, 47), "redo": (366, 47),
    "first": (409, 47), "prev": (445, 47), "next_annot": (481, 47), "next": (517, 47), "last": (553, 47),
    "new_page": (589, 47), "new_page_dd": (619, 47), "del_page": (655, 47), "fullscreen": (698, 47),
    "bold": (748, 47), "italic": (784, 47), "underline": (820, 47), "strike": (856, 47), "super": (892, 47),
    "sub": (928, 47), "align_left": (964, 47), "align_center": (1000, 47), "align_right": (1036, 47),
    "pen": (20, 83), "pen_dd": (50, 83), "eraser": (86, 83), "eraser_dd": (117, 83), "highlighter": (152, 83),
    "laser": (188, 83), "laser_dd": (219, 83), "pdf_text": (255, 83), "pdf_text_dd": (285, 83), "image": (321, 83),
    "text": (357, 83), "link": (393, 83), "latex": (429, 83), "shape": (465, 83), "shape_dd": (495, 83),
    "rot_snap": (538, 83), "grid_snap": (574, 83), "select": (617, 83), "select_dd": (647, 83),
    "vspace": (683, 83), "hand": (719, 83), "setsquare": (755, 83), "compass": (791, 83), "default_tool": (834, 83),
    "size_fine": (877, 83), "size_medium": (913, 83), "size_thick": (949, 83), "fill": (992, 83),
    "black": (1035, 83), "green": (1071, 83), "cyan": (1107, 83), "lime": (1143, 83), "blue": (1179, 83),
    "gray": (1215, 83), "red": (1251, 83),
    "layer_dd": (318, 657), "zoom100": (1025, 657), "zoom_fit": (1061, 657), "zoom_out": (1097, 657),
}
# dropdown popover entries: (x, y)
DD = {
    "shape": {"rect": (470, 135), "ellipse": (470, 165), "arrow": (470, 195), "double_arrow": (470, 225),
              "line": (470, 255), "coords": (470, 285), "spline": (470, 315), "recognizer": (470, 345)},
    "select": {"smart": (600, 135), "rect": (600, 165), "region": (600, 195), "ml_rect": (600, 225),
               "ml_region": (600, 255), "object": (600, 285)},
    "eraser": {"standard": (110, 131), "whiteout": (110, 159), "delete": (110, 187)},
    "pen": {"plain": (90, 131), "dash": (90, 157), "dashdot": (90, 183), "dot": (90, 209)},
    "pdf_text": {"linear": (280, 135), "rect": (280, 165)},
    "laser": {"pen": (200, 135), "highlighter": (200, 165)},
}
MENU_X = {"File": 24, "Edit": 62, "View": 109, "Navigation": 187, "Journal": 259, "Tools": 331, "Plugin": 376,
          "Help": 430}
# menubar entries: title -> (x of the entries, {label: y centre})
MENU = {
    "File": (100, {"New": 50, "Open": 82, "Recent": 114, "Annotate PDF": 146, "Save": 178, "Save As": 210,
                   "Export as PDF": 255, "Export as": 287, "Print": 332, "Quit": 364}),
    "Edit": (110, {"Undo": 50, "Redo": 82, "Cut": 127, "Copy": 159, "Paste": 191, "Select All": 236, "Find": 281,
                   "Delete": 326, "Arrange": 371, "Layer Up": 416, "Layer Down": 448, "Rotation Snapping": 493,
                   "Grid Snapping": 525, "Preferences": 570, "Toolbars": 602}),
    "View": (150, {"Pair Pages": 50, "Presentation": 82, "Fullscreen": 114, "Toolbars": 159, "Menubar": 191,
                   "Sidebar": 223, "Layout": 268, "Cols/Rows": 300, "Zoom In": 345, "Zoom Out": 377,
                   "Normal Size": 409, "Zoom to Fit": 441}),
    "Navigation": (300, {"First": 50, "Previous": 82, "Jump Back": 114, "Goto": 146, "Jump Forward": 178,
                         "Next": 210, "Last": 242, "Prev Layer": 287, "Next Layer": 319, "Top Layer": 351,
                         "Next Annotated": 396, "Prev Annotated": 428}),
    "Journal": (340, {"New Page Before": 50, "New Page After": 82, "New Page at End": 114, "Duplicate Page": 146,
                      "Move Page Up": 178, "Move Page Down": 210, "Append PDF Pages": 242, "Page Template": 274,
                      "Delete Page": 306, "Layer Above": 351, "Layer Below": 383, "Delete Layer": 415,
                      "Merge Layer Down": 447, "Rename Layer": 479, "Paper Format": 524, "Paper Color": 556,
                      "Paper Background": 588}),
    "Tools": (400, {"Pen": 50, "Eraser": 82, "Select Linear Text": 114, "Select Text In Rectangle": 146,
                    "Highlighter": 178, "Text": 210, "Link": 242, "LaTeX": 274, "Image": 306, "Default Tool": 338,
                    "Drawing Type": 383, "Select Rectangle": 428, "Select Region": 460, "Select ML Rectangle": 492,
                    "Select ML Region": 524, "Select Object": 556, "Smart Select": 588, "Vertical Space": 620,
                    "Hand Tool": 652, "Setsquare": 684}),
}
CANVAS_Y0, CANVAS_Y1 = 106, 648

# ----------------------------------------------------------------------------------------------------------------
# image helpers
# ----------------------------------------------------------------------------------------------------------------
def parse_ppm(data: bytes) -> np.ndarray:
    # "P6\n<w> <h>\n255\n<raw>"
    parts = data.split(b"\n", 3)
    w, h = (int(v) for v in parts[1].split())
    return np.frombuffer(parts[3], dtype=np.uint8, count=w * h * 3).reshape(h, w, 3)


def write_png(path: str | Path, img: np.ndarray) -> None:
    h, w = img.shape[:2]
    raw = b"".join(b"\x00" + img[y].tobytes() for y in range(h))

    def chunk(tag: bytes, body: bytes) -> bytes:
        c = struct.pack(">I", len(body)) + tag + body
        return c + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
    Path(path).write_bytes(png)


def write_solid_png(path: str | Path, w: int, h: int, rgb=(255, 0, 0), pattern=True) -> None:
    img = np.zeros((h, w, 3), dtype=np.uint8)
    img[:, :] = rgb
    if pattern:
        img[: h // 2, : w // 2] = (0, 0, 255)
        img[h // 2 :, w // 2 :] = (0, 160, 0)
    write_png(path, img)


def region(img: np.ndarray, x0, y0, x1, y1) -> np.ndarray:
    return img[max(0, int(y0)) : int(y1), max(0, int(x0)) : int(x1)]


def count_color(img: np.ndarray, rgb, tol=40) -> int:
    d = np.abs(img.astype(int) - np.array(rgb, dtype=int)).sum(axis=2)
    return int((d <= tol).sum())


def frame_diff(a: np.ndarray, b: np.ndarray, thresh=24) -> int:
    d = np.abs(a.astype(int) - b.astype(int)).sum(axis=2)
    return int((d > thresh).sum())


def bbox_of_mask(mask: np.ndarray):
    ys, xs = np.where(mask)
    if len(xs) == 0:
        return None
    return int(xs.min()), int(ys.min()), int(xs.max()), int(ys.max())


# ----------------------------------------------------------------------------------------------------------------
# .xopp helpers
# ----------------------------------------------------------------------------------------------------------------
@dataclass
class Stroke:
    tool: str
    color: str
    width: float
    pts: list
    attrs: dict
    layer: int = 0
    page: int = 0

    @property
    def bbox(self):
        xs = [p[0] for p in self.pts]
        ys = [p[1] for p in self.pts]
        return min(xs), min(ys), max(xs), max(ys)


@dataclass
class Doc:
    pages: list = field(default_factory=list)  # list[dict(width,height,bg,layers=[{strokes,texts,images}])]
    path: str = ""

    def all(self, kind):
        out = []
        for pi, p in enumerate(self.pages):
            for li, l in enumerate(p["layers"]):
                out.extend(l[kind])
        return out

    @property
    def strokes(self):
        return self.all("strokes")

    @property
    def texts(self):
        return self.all("texts")

    @property
    def images(self):
        return self.all("images")


@dataclass
class TextItem:
    font: str
    size: float
    color: str
    x: float
    y: float
    text: str
    attrs: dict
    page: int = 0
    layer: int = 0


@dataclass
class ImageItem:
    left: float
    top: float
    right: float
    bottom: float
    attrs: dict
    page: int = 0
    layer: int = 0

    @property
    def w(self):
        return self.right - self.left

    @property
    def h(self):
        return self.bottom - self.top


def read_xopp(path: str | Path) -> Doc:
    raw = Path(path).read_bytes()
    try:
        raw = gzip.decompress(raw)
    except OSError:
        pass
    root = ET.fromstring(raw)
    doc = Doc(path=str(path))
    for pnode in root.findall("page"):
        page = {
            "width": float(pnode.get("width")),
            "height": float(pnode.get("height")),
            "bg": (pnode.find("background").attrib if pnode.find("background") is not None else {}),
            "layers": [],
        }
        for lnode in pnode.findall("layer"):
            layer = {"strokes": [], "texts": [], "images": [], "name": lnode.get("name")}
            for s in lnode.findall("stroke"):
                widths = (s.get("width") or "0").split()
                nums = [float(v) for v in (s.text or "").split()]
                pts = [(nums[i], nums[i + 1]) for i in range(0, len(nums) - 1, 2)]
                layer["strokes"].append(
                    Stroke(s.get("tool", "pen"), s.get("color", ""), float(widths[0]), pts, dict(s.attrib))
                )
            for t in lnode.findall("text"):
                layer["texts"].append(
                    TextItem(
                        t.get("font", ""),
                        float(t.get("size", 0)),
                        t.get("color", ""),
                        float(t.get("x", 0)),
                        float(t.get("y", 0)),
                        t.text or "",
                        dict(t.attrib),
                    )
                )
            for i in lnode.findall("image"):
                layer["images"].append(
                    ImageItem(
                        float(i.get("left", 0)), float(i.get("top", 0)), float(i.get("right", 0)), float(i.get("bottom", 0)),
                        dict(i.attrib),
                    )
                )
            page["layers"].append(layer)
        doc.pages.append(page)
    # tag page/layer index on items
    for pi, p in enumerate(doc.pages):
        for li, l in enumerate(p["layers"]):
            for k in ("strokes", "texts", "images"):
                for o in l[k]:
                    o.page, o.layer = pi, li
    return doc


def write_xopp(path: str | Path, pages=1, width=595.275590551181, height=841.889763779528, bg="solid:#ffffffff:plain",
               strokes=(), pdf=None, layers=1, images=()) -> None:
    """Create a minimal fixture. strokes = list of dict(page, layer, tool, color, width, pts)."""
    ns = ["<?xml version='1.0' standalone='no'?>", '<xournal creator="xopp-e2e" fileversion="4">', "<title>fixture</title>"]
    for p in range(pages):
        ns.append(f'<page width="{width}" height="{height}">')
        if pdf and p == 0:
            ns.append(f'<background type="pdf" domain="absolute" filename="{pdf}" pageno="1"/>')
        elif pdf:
            ns.append(f'<background type="pdf" pageno="{p + 1}"/>')
        else:
            _, color, style = bg.split(":")
            ns.append(f'<background type="solid" color="{color}" style="{style}"/>')
        for l in range(layers):
            ns.append("<layer>")
            for s in strokes:
                if s.get("page", 0) == p and s.get("layer", 0) == l:
                    pts = " ".join(f"{x:.2f} {y:.2f}" for x, y in s["pts"])
                    ns.append(
                        f'<stroke tool="{s.get("tool", "pen")}" color="{s.get("color", "#000000ff")}" '
                        f'width="{s.get("width", 1.41)}">{pts}</stroke>'
                    )
            for im in images:
                if im.get("page", 0) == p and im.get("layer", 0) == l:
                    import base64
                    data = base64.b64encode(Path(im["file"]).read_bytes()).decode()
                    ns.append(f'<image left="{im["x"]}" top="{im["y"]}" right="{im["x"] + im["w"]}" '
                              f'bottom="{im["y"] + im["h"]}">{data}</image>')
            ns.append("</layer>")
        ns.append("</page>")
    ns.append("</xournal>")
    with gzip.open(path, "wb") as f:
        f.write("\n".join(ns).encode())


def make_pdf(path: str | Path, pages=2, texts=None, links=()) -> None:
    """Hand-written minimal PDF (Helvetica text, 612x792) - no external dependencies.

    links: (page index, (x1, y1, x2, y2) in PDF points from the bottom left, target) where target is a page index
    (internal link) or a URI string.
    """
    texts = texts or [f"E2E PDF page {i + 1}" for i in range(pages)]
    objs = []
    objs.append(b"<< /Type /Catalog /Pages 2 0 R >>")
    kids = " ".join(f"{3 + 2 * i} 0 R" for i in range(pages))
    objs.append(f"<< /Type /Pages /Kids [{kids}] /Count {pages} >>".encode())
    fontobj = 3 + 2 * pages
    annot_nums = {}
    for n, (pg, _rect, _target) in enumerate(links):
        annot_nums.setdefault(pg, []).append(fontobj + 1 + n)
    for i in range(pages):
        annots = ""
        if i in annot_nums:
            annots = " /Annots [" + " ".join(f"{a} 0 R" for a in annot_nums[i]) + "]"
        objs.append(
            f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents {4 + 2 * i} 0 R "
            f"/Resources << /Font << /F1 {fontobj} 0 R >> >>{annots} >>".encode()
        )
        stream = f"BT /F1 40 Tf 72 700 Td ({texts[i]}) Tj ET 0.9 0.2 0.2 rg 72 500 200 120 re f".encode()
        objs.append(b"<< /Length %d >>\nstream\n" % len(stream) + stream + b"\nendstream")
    objs.append(b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>")
    for pg, (x1, y1, x2, y2), target in links:
        if isinstance(target, int):
            action = f"/Dest [{3 + 2 * target} 0 R /XYZ null null null]"
        else:
            action = f"/A << /S /URI /URI ({target}) >>"
        objs.append(f"<< /Type /Annot /Subtype /Link /Rect [{x1} {y1} {x2} {y2}] /Border [0 0 0] {action} >>"
                    .encode())
    out = bytearray(b"%PDF-1.4\n")
    offs = []
    for i, o in enumerate(objs):
        offs.append(len(out))
        out += f"{i + 1} 0 obj\n".encode() + o + b"\nendobj\n"
    xref = len(out)
    out += f"xref\n0 {len(objs) + 1}\n0000000000 65535 f \n".encode()
    for o in offs:
        out += f"{o:010d} 00000 n \n".encode()
    out += f"trailer\n<< /Size {len(objs) + 1} /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n".encode()
    Path(path).write_bytes(bytes(out))


def make_gif(path: str | Path, frames=4, size=96) -> bool:
    """Animated GIF through ffmpeg (changes colour every frame)."""
    try:
        subprocess.run(
            ["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi", "-i",
             f"testsrc2=size={size}x{size}:rate=4:duration={frames / 4}", "-loop", "0", str(path)],
            check=True, timeout=30)
        return True
    except Exception:
        return False


# ----------------------------------------------------------------------------------------------------------------
# keyboard helpers
# ----------------------------------------------------------------------------------------------------------------
MOD_KEYS = {"ctrl": "Control_L", "control": "Control_L", "shift": "Shift_L", "alt": "Alt_L", "super": "Super_L"}


class Injector:
    """Wrapper around the xopp-inject helper (one process per compositor)."""

    def __init__(self, binary: str, env: dict, w=SCREEN_W, h=SCREEN_H):
        self.proc = subprocess.Popen(
            [binary, "-W", str(w), "-H", str(h)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, env=env, text=True, bufsize=1)
        line = self.proc.stdout.readline().strip()
        if line != "ready":
            err = self.proc.stderr.read() if self.proc.poll() is not None else ""
            raise RuntimeError(f"xopp-inject did not become ready: {line!r} {err}")
        self.lock = threading.Lock()

    def cmd(self, line: str) -> None:
        with self.lock:
            self.proc.stdin.write(line + "\n")
            self.proc.stdin.flush()
            r = self.proc.stdout.readline().strip()
        if r != "ok":
            raise RuntimeError(f"inject '{line}' -> {r!r}")

    def close(self):
        try:
            self.cmd("quit")
        except Exception:
            pass
        try:
            self.proc.wait(timeout=2)
        except Exception:
            self.proc.kill()


# ----------------------------------------------------------------------------------------------------------------
# Session: private D-Bus + cage + capture
# ----------------------------------------------------------------------------------------------------------------
class Session:
    def __init__(self, build_dir: Path, art_dir: Path, video: bool = True, fps: int = 20, renderer: str | None = None,
                 inject: str | None = None, log_dir: Path | None = None):
        self.inject_bin = inject
        self.build_dir = Path(build_dir).resolve()
        self.art = Path(art_dir).resolve()
        # per-session files (cage.log, raw video); several sessions can share one artifact dir by using distinct log dirs
        self.log_dir = Path(log_dir).resolve() if log_dir else self.art
        self.video = video
        self.fps = fps
        self.renderer = renderer
        self.rt = Path(tempfile.mkdtemp(prefix="xopp-e2e-rt-"))
        os.chmod(self.rt, 0o700)
        self.base_env = {k: v for k, v in os.environ.items() if k not in
                         ("WAYLAND_DISPLAY", "DISPLAY", "DBUS_SESSION_BUS_ADDRESS", "XDG_SESSION_TYPE")}
        self.base_env.update(XDG_RUNTIME_DIR=str(self.rt), GDK_BACKEND="wayland", NO_AT_BRIDGE="1",
                             LC_ALL="C.UTF-8", LANG="C.UTF-8", LANGUAGE="C",
                             GSETTINGS_BACKEND="memory", GTK_USE_PORTAL="0", GIO_USE_VFS="local",
                             GIO_USE_VOLUME_MONITOR="unix")
        self.procs: list[subprocess.Popen] = []
        self.frame = None
        self.frame_seq = 0
        self.frame_t0 = 0.0
        self.frame_lock = threading.Condition()
        self.stop_capture = threading.Event()
        self.ffmpeg = None
        self.t_start = time.monotonic()
        self.markers: list[tuple[float, str]] = []

    # -- lifecycle ----------------------------------------------------------------------------------------------
    def start(self):
        self.art.mkdir(parents=True, exist_ok=True)
        self.log_dir.mkdir(parents=True, exist_ok=True)
        # private session bus: no <servicedir>, so nothing (portals, keyrings, file managers...) is auto-activated
        conf = self.rt / "bus.conf"
        conf.write_text(
            "<!DOCTYPE busconfig PUBLIC '-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN' "
            "'http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd'>\n"
            f"<busconfig><type>session</type><listen>unix:path={self.rt}/bus</listen><auth>EXTERNAL</auth>"
            "<policy context='default'><allow send_destination='*' eavesdrop='true'/><allow eavesdrop='true'/>"
            "<allow own='*'/></policy></busconfig>\n")
        bus = subprocess.Popen(["dbus-daemon", f"--config-file={conf}", "--nofork", "--print-address=1"],
                               env=self.base_env, stdout=subprocess.PIPE, text=True)
        self.procs.append(bus)
        addr = bus.stdout.readline().strip()
        if not addr:
            raise RuntimeError("dbus-daemon failed to start")
        self.base_env["DBUS_SESSION_BUS_ADDRESS"] = addr
        # compositor
        cenv = dict(self.base_env, WLR_BACKENDS="headless", WLR_LIBINPUT_NO_DEVICES="1")
        if os.environ.get("XOPP_E2E_WLR_RENDERER"):
            cenv["WLR_RENDERER"] = os.environ["XOPP_E2E_WLR_RENDERER"]
        self.cage_log = open(self.log_dir / "cage.log", "wb")
        cage = subprocess.Popen(["cage", "-d", "--", "sleep", "86400"], env=cenv, stdout=self.cage_log,
                                stderr=subprocess.STDOUT)
        self.procs.append(cage)
        sock = self.rt / "wayland-0"
        t0 = time.monotonic()
        while not sock.exists():
            if cage.poll() is not None or time.monotonic() - t0 > 15:
                raise RuntimeError("cage did not start; see " + str(self.log_dir / "cage.log"))
            time.sleep(0.05)
        self.base_env["WAYLAND_DISPLAY"] = "wayland-0"
        time.sleep(0.3)
        self.inj = Injector(self.inject_bin or str(self.build_dir / "e2e" / "xopp-inject"), self.base_env)
        self._start_capture()
        self.fresh_frame()  # prime

    def _start_capture(self):
        if self.video:
            vpath = self.log_dir / "e2e-raw.mp4"
            self.ffmpeg = subprocess.Popen(
                ["ffmpeg", "-y", "-loglevel", "error", "-use_wallclock_as_timestamps", "1", "-f", "image2pipe",
                 "-c:v", "ppm", "-i", "-", "-vf", f"fps={self.fps},format=yuv420p", "-c:v", "libx264", "-preset",
                 "veryfast", "-crf", "23", "-movflags", "+faststart", str(vpath)],
                stdin=subprocess.PIPE, stderr=subprocess.DEVNULL)
        self.cap_thread = threading.Thread(target=self._capture_loop, daemon=True)
        self.cap_thread.start()

    def _capture_loop(self):
        period = 1.0 / self.fps
        while not self.stop_capture.is_set():
            t0 = time.monotonic()
            try:
                out = subprocess.run(["grim", "-c", "-t", "ppm", "-"], env=self.base_env, capture_output=True,
                                     timeout=10).stdout
                if out:
                    img = parse_ppm(out)
                    with self.frame_lock:
                        self.frame = img
                        self.frame_t0 = t0
                        self.frame_seq += 1
                        self.frame_lock.notify_all()
                    if self.ffmpeg and self.ffmpeg.stdin:
                        try:
                            self.ffmpeg.stdin.write(out)
                        except (BrokenPipeError, ValueError):
                            self.ffmpeg = None
            except Exception:
                pass
            dt = time.monotonic() - t0
            if dt < period:
                time.sleep(period - dt)

    def fresh_frame(self, timeout=5.0) -> np.ndarray:
        """A frame whose capture started after this call."""
        t = time.monotonic()
        with self.frame_lock:
            ok = self.frame_lock.wait_for(lambda: self.frame is not None and self.frame_t0 >= t, timeout)
            if self.frame is None:
                raise RuntimeError("no frame captured")
            return self.frame.copy()

    def mark(self, label: str):
        self.markers.append((time.monotonic() - self.t_start, label))

    def stop(self):
        self.stop_capture.set()
        try:
            self.cap_thread.join(timeout=5)
        except Exception:
            pass
        if self.ffmpeg and self.ffmpeg.stdin:
            try:
                self.ffmpeg.stdin.close()
                self.ffmpeg.wait(timeout=60)
            except Exception:
                self.ffmpeg.kill()
        try:
            self.inj.close()
        except Exception:
            pass
        for p in reversed(self.procs):
            try:
                p.terminate()
                p.wait(timeout=3)
            except Exception:
                p.kill()
        shutil.rmtree(self.rt, ignore_errors=True)

    # -- dbus helpers ------------------------------------------------------------------------------------------
    def gdbus(self, args, timeout=5):
        r = subprocess.run(["gdbus", *args], env=self.base_env, capture_output=True, text=True, timeout=timeout)
        return r.returncode, r.stdout.strip(), r.stderr.strip()


# ----------------------------------------------------------------------------------------------------------------
# Test context
# ----------------------------------------------------------------------------------------------------------------
class CheckFailed(Exception):
    pass


@dataclass
class Result:
    name: str
    group: str
    status: str = "PASS"  # PASS / FAIL / ERROR / SKIP
    checks: list = field(default_factory=list)
    shots: list = field(default_factory=list)
    seconds: float = 0.0
    error: str = ""
    t_start: float = 0.0
    t_end: float = 0.0
    notes: list = field(default_factory=list)


class T:
    """Context handed to every scenario; owns one app instance."""

    def __init__(self, sess: Session, name: str, group: str, shot_dir: Path, work_dir: Path):
        self.sess = sess
        self.res = Result(name, group)
        self.shot_dir = shot_dir
        self.work = work_dir
        shot_dir.mkdir(parents=True, exist_ok=True)
        work_dir.mkdir(parents=True, exist_ok=True)
        self.app: subprocess.Popen | None = None
        self.app_log = None
        self.doc_path: Path | None = None
        self.mods_down: list[str] = []
        self._nshot = 0
        self.xdg = work_dir / "xdg"
        self.page_rect = None
        self.page_w_pt = 595.2756
        self.zoom = None

    # -- bookkeeping --------------------------------------------------------------------------------------------
    def check(self, cond: bool, msg: str, detail: str = ""):
        self.res.checks.append({"ok": bool(cond), "msg": msg, "detail": detail})
        if not cond:
            self.res.status = "FAIL" if self.res.status != "ERROR" else "ERROR"
        return bool(cond)

    def note(self, msg: str):
        self.res.notes.append(msg)

    def snap(self, label="shot", img=None) -> Path:
        img = self.sess.fresh_frame() if img is None else img
        self._nshot += 1
        p = self.shot_dir / f"{self._nshot:02d}-{re.sub(r'[^A-Za-z0-9_.-]+', '_', label)}.png"
        write_png(p, img)
        self.res.shots.append((label, str(p.relative_to(self.sess.art))))
        return p

    # -- app lifecycle ------------------------------------------------------------------------------------------
    def settings_xml(self, extra: dict | None = None) -> str:
        props = {
            "autosaveEnabled": "false",
            "autoloadMostRecent": "false",
            "autoloadPdfXoj": "false",
            "disableAudio": "true",
            "defaultSaveName": "e2e",
            "showSidebar": "false",
            "maximized": "true",
            **LEGACY_CHROME,
        }
        if extra:
            props.update(extra)
        body = "\n".join(f'  <property name="{k}" value="{v}"/>' for k, v in props.items() if v is not None)
        return f'<?xml version="1.0" encoding="UTF-8"?>\n<settings>\n{body}\n</settings>\n'

    def launch(self, doc: str | Path | None = None, args=(), settings: dict | None = None, wait=True,
               extra_env: dict | None = None, plugins: list | None = None, timeout=40, keep_settings=False):
        """Start a fresh xournalpp with throw-away XDG dirs. Returns once the window is mapped."""
        for sub in ("config", "data", "cache", "state"):
            (self.xdg / sub).mkdir(parents=True, exist_ok=True)
        cfg = self.xdg / "config" / "xournalpp"
        cfg.mkdir(parents=True, exist_ok=True)
        s = dict(settings or {})
        if plugins:
            s["pluginEnabled"] = ",".join(str(self.sess.build_dir / "plugins" / pl) for pl in plugins)
        if not keep_settings:
            (cfg / "settings.xml").write_text(self.settings_xml(s))
        env = dict(self.sess.base_env, XDG_CONFIG_HOME=str(self.xdg / "config"), XDG_DATA_HOME=str(self.xdg / "data"),
                   XDG_CACHE_HOME=str(self.xdg / "cache"), XDG_STATE_HOME=str(self.xdg / "state"),
                   GTK_A11Y="none", G_MESSAGES_DEBUG="", HOME=str(self.work / "home"))
        (self.work / "home").mkdir(exist_ok=True)
        if self.sess.renderer:
            env["GSK_RENDERER"] = self.sess.renderer
        env.update(extra_env or {})
        binary = str(self.sess.build_dir / "xournalpp")
        cmd = [binary, *args]
        if doc:
            cmd.append(str(doc))
            self.doc_path = Path(doc)
        self.app_log = open(self.work / "app.log", "wb")
        before = self.sess.fresh_frame()
        self.app = subprocess.Popen(cmd, env=env, cwd=str(self.work), stdout=self.app_log, stderr=subprocess.STDOUT)
        self.t_launch = time.monotonic()
        if wait:
            self.wait_window(before, timeout)
        return self.app

    def wait_window(self, baseline: np.ndarray, timeout=40):
        t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            if self.app.poll() is not None:
                raise RuntimeError(f"app exited early (code {self.app.returncode}); see {self.work / 'app.log'}")
            f = self.sess.fresh_frame()
            if frame_diff(baseline, f) > 100_000:  # a real window is mostly non-black
                break
            time.sleep(0.1)
        else:
            raise RuntimeError("window did not appear")
        self.settle(timeout=10, quiet=0.4)
        self.sess.mark(self.res.name)

    def alive(self) -> bool:
        return self.app is not None and self.app.poll() is None

    def kill_app(self):
        if self.app and self.app.poll() is None:
            self.app.terminate()
            try:
                self.app.wait(timeout=5)
            except Exception:
                self.app.kill()
                self.app.wait()

    def wait_exit(self, timeout=8) -> bool:
        try:
            self.app.wait(timeout=timeout)
            return True
        except subprocess.TimeoutExpired:
            return False

    # -- screen ---------------------------------------------------------------------------------------------------
    def frame(self) -> np.ndarray:
        return self.sess.fresh_frame()

    def settle(self, timeout=4.0, quiet=0.25, max_diff=30):
        """Wait until the screen stops changing for `quiet` seconds (caret blink tolerated via max_diff px)."""
        t0 = time.monotonic()
        prev = self.sess.fresh_frame()
        last_change = time.monotonic()
        while time.monotonic() - t0 < timeout:
            cur = self.sess.fresh_frame()
            if frame_diff(prev, cur) > max_diff:
                last_change = time.monotonic()
            elif time.monotonic() - last_change >= quiet:
                return cur
            prev = cur
        return prev

    def wait_for(self, pred, timeout=8.0, interval=0.1, what="condition"):
        t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            try:
                v = pred()
            except Exception:
                v = None
            if v:
                return v
            time.sleep(interval)
        return None

    def find_page(self, img=None):
        """Locate the page (white rectangle) in the canvas area. Returns (x0, y0, x1, y1), inclusive pixels."""
        img = self.frame() if img is None else img
        cv = img[CANVAS_Y0 + 2 : CANVAS_Y1 - 2]
        white = (cv[..., 0] > 250) & (cv[..., 1] > 250) & (cv[..., 2] > 250)
        cols, rows = white.sum(axis=0), white.sum(axis=1)
        if cols.max() < 40:
            return None
        xs = np.where(cols >= 0.5 * cols.max())[0]
        ys = np.where(rows >= 0.5 * rows.max())[0]
        # a page taller than the viewport is clipped at the canvas edge
        self.page_rect = (int(xs.min()), int(ys.min()) + CANVAS_Y0 + 2, int(xs.max()), int(ys.max()) + CANVAS_Y0 + 2)
        return self.page_rect

    def pt(self, x: float, y: float):
        """Page coordinates (pt) -> screen pixel, assuming zoom 100% (1 px == 1 pt) and the cached page origin."""
        x0, y0 = self.page_rect[0], self.page_rect[1]
        return int(round(x0 + x * self.scale)), int(round(y0 + y * self.scale))

    @property
    def scale(self):
        if not self.page_rect or not getattr(self, "page_w", None):
            return 1.0
        return (self.page_rect[2] - self.page_rect[0] + 1) / self.page_w

    def start(self, width=800, height=480, pages=1, strokes=(), doc_name="doc.xopp", pdf=None, images=(), **kw):
        """Fixture document + launch + locate page. The page fits the 1280x720 viewport at 100% zoom."""
        self.page_w = width
        p = self.fixture(doc_name, pages=pages, width=width, height=height, strokes=strokes, pdf=pdf, images=images)
        self.launch(p, **kw)
        self.park_pointer()
        self.settle()
        self.find_page()
        return p

    def park_pointer(self):
        self.move(8, 330)
        time.sleep(0.05)

    # -- input ----------------------------------------------------------------------------------------------------
    def move(self, x, y):
        self.sess.inj.cmd(f"m {int(x)} {int(y)}")

    def down(self, btn="left"):
        self.sess.inj.cmd(f"b {btn} 1")

    def up(self, btn="left"):
        self.sess.inj.cmd(f"b {btn} 0")

    def click(self, x, y, btn="left", count=1, gap=0.06):
        self.move(x, y)
        time.sleep(0.03)
        for i in range(count):
            self.down(btn)
            time.sleep(0.03)
            self.up(btn)
            if i + 1 < count:
                time.sleep(gap)
        self.sess.inj.cmd("sync")

    def drag(self, pts, btn="left", step=4.0, delay=0.008, hold_after=0.05, mods=()):
        """Press at pts[0], move along the polyline (interpolated every ~step px), release at the last point."""
        for m in mods:
            self.mod_down(m)
        x0, y0 = pts[0]
        self.move(x0, y0)
        time.sleep(0.04)
        self.down(btn)
        time.sleep(0.03)
        n_samples = 0
        cx, cy = x0, y0
        for (x1, y1) in pts[1:]:
            dist = max(abs(x1 - cx), abs(y1 - cy))
            n = max(1, int(dist / step))
            for i in range(1, n + 1):
                self.move(cx + (x1 - cx) * i / n, cy + (y1 - cy) * i / n)
                n_samples += 1
                time.sleep(delay)
            cx, cy = x1, y1
        time.sleep(hold_after)
        self.up(btn)
        for m in reversed(mods):
            self.mod_up(m)
        self.sess.inj.cmd("sync")
        self.settle(timeout=2, quiet=0.15)
        return n_samples

    def scroll(self, dy=0, dx=0, steps_gap=0.03):
        if dy:
            self.sess.inj.cmd(f"s v {dy}")
        if dx:
            self.sess.inj.cmd(f"s h {dx}")
        self.sess.inj.cmd("sync")

    def key(self, name, mods=()):
        """Tap a key, e.g. key('p'), key('s', ['ctrl']), key('Return')."""
        for m in mods:
            self.mod_down(m)
        self.sess.inj.cmd(f"k {name}")
        for m in reversed(mods):
            self.mod_up(m)
        self.sess.inj.cmd("sync")
        time.sleep(0.04)

    def combo(self, spec: str):
        """combo('ctrl+shift+p')"""
        parts = spec.split("+")
        mods, key = parts[:-1], parts[-1]
        self.key(key, mods)

    def mod_down(self, m):
        self.sess.inj.cmd(f"kd {MOD_KEYS[m.lower()]}")
        time.sleep(0.02)

    def mod_up(self, m):
        self.sess.inj.cmd(f"ku {MOD_KEYS[m.lower()]}")
        time.sleep(0.02)

    def type_path(self, path):
        """Replace the whole content of the focused entry with `path` (select-all first)."""
        self.combo("ctrl+a")
        self.type(str(path))

    def type(self, text):
        self.sess.inj.cmd("type " + text)
        self.sess.inj.cmd("sync")
        time.sleep(0.05)

    # -- app state (read-only GAction introspection over D-Bus) ---------------------------------------------------
    def action_state(self, name: str, scope="win"):
        path = WIN_PATH if scope == "win" else APP_PATH
        rc, out, err = self.sess.gdbus(["call", "--session", "--dest", APP_ID, "--object-path", path, "--method",
                                        "org.gtk.Actions.Describe", name])
        if rc != 0:
            return None
        # ((true, <int32 1>, []),)  or  ((true, <'plain'>, []),)
        m = re.search(r"<(.*)>", out)
        if not m:
            return None
        v = m.group(1)
        m2 = re.match(r"(?:u?int\d+|double|byte)\s+(-?[\d.]+)", v)
        if m2:
            return float(m2.group(1)) if "." in m2.group(1) else int(m2.group(1))
        if v in ("true", "false"):
            return v == "true"
        return v.strip("'")

    def action(self, name: str, scope="win"):
        """Activate a GAction. Setup shortcut only - never used for the behaviour under test."""
        path = WIN_PATH if scope == "win" else APP_PATH
        return self.sess.gdbus(["call", "--session", "--dest", APP_ID, "--object-path", path, "--method",
                                "org.gtk.Actions.Activate", name, "[]", "{}"])

    # -- toolbar / menus (all real pointer clicks) ---------------------------------------------------------------
    def top_row_shift(self) -> int:
        """The first top toolbar is centred when it fits: x shift of its first button versus the calibrated table."""
        band = self.frame()[chrome_y(47) - 8 : chrome_y(47) + 8, :640]
        xs = np.nonzero((band.sum(axis=2) < 450).any(axis=0))[0]
        return max(0, int(xs[0]) - 11) if len(xs) else 0

    def tb(self, name, btn="left", count=1):
        x, y = TB[name]
        if y == 47:
            x += self.top_row_shift()
        self.click(x, chrome_y(y), btn, count)
        time.sleep(0.08)

    def dropdown(self, group: str, item: str, arrow: str | None = None):
        """Open a toolbar dropdown arrow and click one of its items."""
        self.tb(arrow or f"{group}_dd")
        self.settle(timeout=2, quiet=0.15)
        x, y = DD[group][item]
        self.click(x, y + HEADER_H)
        self.settle(timeout=2, quiet=0.15)

    def tool(self, name: str):
        """Select a tool through the toolbar (primary buttons)."""
        self.tb(name)
        self.settle(timeout=2, quiet=0.12)

    def tool_active(self, name: str) -> bool:
        """True when the toolbar button shows the 'checked' highlight (pixel probe at the button's corner)."""
        x, y = TB[name]
        if y == 47:
            x += self.top_row_shift()
        y = chrome_y(y)
        img = self.frame()
        corner = img[y - 14 : y - 10, x - 14 : x - 10].reshape(-1, 3).mean(axis=0)
        # Checked buttons get a tinted pill: neutral grey (classic) or the accent tint (keyboard-first chrome).
        r, g, b = (int(v) for v in corner)
        return bool(r < 245 and (abs(r - b) < 12 or b - r > 12))

    def menu_open(self, title: str):
        self.click(MENU_X[title], 16 + HEADER_H)
        self.settle(timeout=2, quiet=0.12)

    def menu(self, title: str, label: str):
        """Menubar > entry (real clicks; entry rows are calibrated for the default menu layout)."""
        x, items = MENU[title]
        self.menu_open(title)
        self.click(x, items[label] + HEADER_H)
        self.settle(timeout=2, quiet=0.12)

    def color(self, name: str):
        self.tb(name)

    # -- documents ------------------------------------------------------------------------------------------------
    def save(self, timeout=10, via="toolbar"):
        """Save in place. via='toolbar' clicks the Save button (real click); via='shortcut' presses Ctrl+S."""
        before = self.doc_path.stat().st_mtime_ns if self.doc_path and self.doc_path.exists() else 0
        if via == "toolbar":
            self.tb("save")
        else:
            self.combo("ctrl+s")

        def saved():
            return self.doc_path.exists() and self.doc_path.stat().st_mtime_ns != before

        ok = self.wait_for(saved, timeout, what="save")
        if ok:
            # The blocking save job restores action sensitivity and canvas focus after writing the file.
            self.settle(quiet=0.5)
        return bool(ok)

    def doc(self) -> Doc:
        return read_xopp(self.doc_path)

    def fixture(self, name="doc.xopp", **kw) -> Path:
        p = self.work / name
        write_xopp(p, **kw)
        return p

    def quit_discard(self):
        """Ctrl+Q and, if a 'save?' dialog shows, press the discard response via keyboard."""
        self.combo("ctrl+q")


# ----------------------------------------------------------------------------------------------------------------
# registry & runner
# ----------------------------------------------------------------------------------------------------------------
SCENARIOS: list[tuple[str, str, callable]] = []


def scenario(name: str, group: str = "core"):
    def deco(fn):
        SCENARIOS.append((name, group, fn))
        return fn

    return deco


def run_scenario(sess: Session, name: str, group: str, fn, art: Path) -> Result:
    safe = name.replace("/", "_")
    t = T(sess, name, group, art / "shots" / safe, art / "work" / safe)
    t.res.t_start = time.monotonic() - sess.t_start
    t0 = time.monotonic()
    try:
        fn(t)
    except CheckFailed as e:
        t.check(False, str(e))
    except Exception as e:  # harness / infrastructure problem
        t.res.status = "ERROR"
        t.res.error = "".join(traceback.format_exception_only(type(e), e)).strip() + "\n" + traceback.format_exc()
    finally:
        try:
            if t.alive():
                try:
                    t.snap("final")
                except Exception:
                    pass
        except Exception:
            pass
        t.kill_app()
        if t.res.status == "PASS" and not t.res.checks:
            t.res.status = "ERROR"
            t.res.error = "scenario made no checks"
        t.res.seconds = time.monotonic() - t0
        t.res.t_end = time.monotonic() - sess.t_start
        # crash heuristic: look at the app log
        try:
            log = (t.work / "app.log").read_text(errors="replace")
            if re.search(r"Segmentation fault|SIGSEGV|core dumped|Gtk-ERROR|GLib-ERROR|assertion .* failed", log):
                t.res.notes.append("app.log contains crash/assertion markers")
        except Exception:
            pass
    return t.res
