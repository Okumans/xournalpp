"""
Xournal++ interactive end-to-end harness (stdlib + numpy).

Everything the application sees arrives through the *real* input path:

    xopp-inject (zwlr_virtual_pointer_v1 / zwp_virtual_keyboard_v1)
      -> wlroots compositor (cage, headless backend)
      -> wl_pointer / wl_keyboard events on the app's surface
      -> GDK Wayland backend -> GdkEvent -> GtkEventController / GtkGesture
      -> Xournal++ InputContext / handlers

Assertions are made on (i) the saved .xopp file, (ii) pixels grabbed with grim from the compositor.

The application has a single keyboard-first chrome: a header bar with the tool strip, a floating colour palette on the
canvas and a status line. Scenarios drive it with bare keys, accelerators and the Ctrl+K command palette wherever
possible (``T.tool``, ``T.command``, ``T.combo``); the calibrated pointer targets below (``KEYBOARD``, ``SWATCH``,
``STATUS``, ``DROPDOWN``) are for the tests whose point is the pointer itself.

The whole package is checked with strict pyright (``test/e2e/pyrightconfig.json``).
"""
from __future__ import annotations

import base64
import gzip
import math
import os
import re
import shutil
import struct
import subprocess
import tempfile
import threading
import time
import traceback
import xml.etree.ElementTree as ET
import zipfile
import zlib
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass, field
from pathlib import Path
from typing import IO, Literal, TypeAlias, Required, TypedDict, cast

import numpy as np
import numpy.typing as npt

SCREEN_W, SCREEN_H = 1280, 720
APP_ID = "com.github.xournalpp.xournalpp"

Point: TypeAlias = tuple[int, int]
Rect: TypeAlias = tuple[int, int, int, int]  # x0, y0, x1, y1
Frame: TypeAlias = npt.NDArray[np.uint8]  # H x W x 3 RGB screenshot
Pt: TypeAlias = tuple[float, float]
RGB: TypeAlias = Sequence[int]


# ----------------------------------------------------------------------------------------------------------------
# UI geometry at 1280x720 (cage headless output). The layout is deterministic in this environment; the numbers are
# calibrated from screenshots. Only pointer-driven tests use them.
# ----------------------------------------------------------------------------------------------------------------
HEADER_BOTTOM = 54            # the header bar (tool strip) ends here, the canvas starts
STATUS_TOP = 692              # the status line starts here, the canvas ends
CANVAS_X0 = 56                # right of the floating colour palette (x 10..50)
CANVAS_Y0, CANVAS_Y1 = HEADER_BOTTOM + 2, STATUS_TOP - 2
PARK: Point = (1245, 380)     # harmless pointer spot: canvas margin, clear of palette, strip, sidebar and page

STRIP_Y = 27                  # centre line of the header bar buttons
PILL_RGB = (207, 224, 246)    # tint of a checked tool strip button
PALETTE_ENTRY_RGB = (235, 235, 235)   # background of the command palette's search entry
PALETTE_ROWS: Rect = (382, 100, 898, 520)     # the command rows below it
CHOOSER_SIDEBAR: Rect = (232, 250, 371, 520)  # the file chooser's places list
CHOOSER_SIDEBAR_RGB = (235, 235, 237)
CHOOSER_FOOTER: Rect = (240, 530, 900, 565)    # white, across the dialog below the places and the file list
CHOOSER_NAME: Rect = (434, 210, 954, 234)     # the name entry of a "save" file chooser
SELECTION_RGB = (181, 205, 233)               # selected text in an entry


@dataclass(frozen=True)
class Layout:
    """A toolbar layout: its name in the layout list and the centres of the header bar tool strip buttons."""

    name: str
    strip: Mapping[str, Point]


# Header bar items that every layout shares.
_HEADER_COMMON: dict[str, Point] = {
    "undo": (23, STRIP_Y), "redo": (63, STRIP_Y),
    "search": (1177, STRIP_Y), "sidebar": (1217, STRIP_Y), "menu": (1257, STRIP_Y),
}

# "Keyboard" (default): select, pen, highlighter, eraser, laser, text, LaTeX, image, shapes.
# TOOL_FILL, SIZE_OR_FONT and drawing modes moved to the contextual style bar below the header.
KEYBOARD = Layout("Keyboard", {
    **_HEADER_COMMON,
    "select": (458, STRIP_Y), "pen": (501, STRIP_Y),
    "highlighter": (537, STRIP_Y), "eraser": (573, STRIP_Y),
    "laser": (608, STRIP_Y), "laser_dd": (639, STRIP_Y), "text": (675, STRIP_Y), "latex": (711, STRIP_Y),
    "image": (747, STRIP_Y), "shape": (790, STRIP_Y), "shape_dd": (820, STRIP_Y),
})

# "Keyboard (more tools)": adds region select, vertical space, hand and link.
KEYBOARD_MORE = Layout("Keyboard (more tools)", {
    **_HEADER_COMMON,
    "select": (371, STRIP_Y), "select_region": (407, STRIP_Y), "select_dd": (437, STRIP_Y),
    "vspace": (473, STRIP_Y), "hand": (509, STRIP_Y), "pen": (551, STRIP_Y),
    "highlighter": (587, STRIP_Y), "eraser": (624, STRIP_Y),
    "laser": (656, STRIP_Y), "laser_dd": (690, STRIP_Y), "text": (726, STRIP_Y), "link": (762, STRIP_Y),
    "latex": (798, STRIP_Y), "image": (834, STRIP_Y), "shape": (877, STRIP_Y), "shape_dd": (907, STRIP_Y),
})

# The floating colour palette: ten swatches in palette order (keys 1..9, 0), then the custom colour button.
# Grid snapping is on by default: shape tools snap their corners to this grid (Settings DEFAULT_GRID_SIZE, 5 mm)
GRID_PT = 14.17
GRID_TOLERANCE = 0.5


def grid_snap(p: tuple[float, float]) -> tuple[float, float]:
    """Where default grid snapping moves a page point: to the nearest grid vertex if it is close enough."""
    v = (round(p[0] / GRID_PT) * GRID_PT, round(p[1] / GRID_PT) * GRID_PT)
    close = math.dist(p, v) < 0.5 * math.hypot(GRID_PT, GRID_PT) * GRID_TOLERANCE
    return v if close else p


COLORS = ("black", "green", "cyan", "lime", "blue", "gray", "red", "magenta", "orange", "yellow")
SWATCH_X = 30
SWATCH_Y0, SWATCH_DY = 166, 40


def swatch_point(name: str) -> Point:
    return SWATCH_X, SWATCH_Y0 + SWATCH_DY * COLORS.index(name)


# Clickable parts of the status line.
STATUS: Mapping[str, Point] = {"page": (1115, 706), "layer": (1191, 706), "zoom": (1253, 706)}

# The five stroke widths in the popover of the "size" button: the offset of each toggle's centre from the button's.
SIZE_POPOVER: Mapping[str, Point] = {
    "very_fine": (-60, 46), "fine": (-30, 46), "medium": (0, 46), "thick": (30, 46), "very_thick": (60, 46),
}

# Popover entries of the tool strip's dropdown arrows (the "Keyboard" layout): (x, y) of each row.
DROPDOWN: Mapping[str, Mapping[str, Point]] = {
    "shape": {"rectangle": (788, 83), "diamond": (788, 113), "ellipse": (788, 143), "line": (788, 173),
              "arrow": (788, 203), "double_arrow": (788, 233)},
}

# Tool -> bare key (the same keys the shortcut sheet lists).
TOOL_KEYS: Mapping[str, str] = {"pen": "p", "highlighter": "h", "eraser": "e", "text": "t", "image": "shift+i",
                                "latex": "m", "laser": "l", "select": "v", "hand": "g"}
# Selection tools have no dropdown in the "Keyboard" layout: pick them with their accelerator or, without one, with a
# query that matches only their Ctrl+K command ("select rectangle" would also rank "Select PDF Text in Rectangle").
SELECT_ACCELS: Mapping[str, str] = {"rect": "ctrl+shift+r", "region": "ctrl+shift+g", "object": "ctrl+shift+o"}
SELECT_COMMANDS: Mapping[str, str] = {"smart": "smart select", "ml_rect": "multi rectangle",
                                      "ml_region": "multi region"}
# Tools without a bare key: their menu accelerator, or the Ctrl+K command that selects them.
TOOL_ACCELS: Mapping[str, str] = {"link": "ctrl+shift+u", "pdf_text": "ctrl+shift+w", "pdf_text_rect": "ctrl+shift+y",
                                  "vspace": "ctrl+shift+v"}
TOOL_COMMANDS: Mapping[str, str] = {"setsquare": "setsquare", "compass": "compass"}


# ----------------------------------------------------------------------------------------------------------------
# image helpers
# ----------------------------------------------------------------------------------------------------------------
def parse_ppm(data: bytes) -> Frame:
    # "P6\n<w> <h>\n255\n<raw>"
    parts = data.split(b"\n", 3)
    w, h = (int(v) for v in parts[1].split())
    return np.ndarray(shape=(h, w, 3), dtype=np.uint8, buffer=parts[3])


def resample_nearest(img: Frame, w: int, h: int) -> Frame:
    """Nearest neighbour resize (keeps the screen recording at one size while a scenario changes the output scale)."""
    ys: npt.NDArray[np.intp] = (np.arange(h) * img.shape[0]) // h
    xs: npt.NDArray[np.intp] = (np.arange(w) * img.shape[1]) // w
    return img[ys][:, xs]


def read_png(path: str | Path) -> Frame:
    """A PNG with 8 bits for each channel, as cairo writes it, over white."""
    data, pos, packed = Path(path).read_bytes(), 8, b""
    width = height = channels = 0
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if kind == b"IHDR":
            width, height, depth, color, _, _, interlaced = struct.unpack(">IIBBBBB", body)
            channels = {2: 3, 6: 4}.get(color, 0)
            if depth != 8 or not channels or interlaced:
                raise ValueError(f"{path}: this kind of PNG is not read here")
        elif kind == b"IDAT":
            packed += body
        pos += length + 12
    raw, stride = zlib.decompress(packed), width * channels
    above, rows = bytearray(stride), bytearray()
    for y in range(height):
        kept, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        if kept in (1, 2):  # the usual ones, fast
            new: Frame = np.ndarray(shape=(width, channels), dtype=np.uint8, buffer=line)
            old: Frame = np.ndarray(shape=(width, channels), dtype=np.uint8, buffer=above)
            line = bytearray((new.cumsum(axis=0, dtype=np.uint8) if kept == 1 else new + old).tobytes())
        for x in range(stride) if kept > 2 else ():
            a, b = line[x - channels] if x >= channels else 0, above[x]
            c = above[x - channels] if x >= channels else 0
            near = min((abs(b - c), 0, a), (abs(a - c), 1, b), (abs(a + b - 2 * c), 2, c))[2]
            line[x] = (line[x] + (0, a, b, (a + b) // 2, near)[kept]) & 255
        rows += line
        above = line
    img: Frame = np.ndarray(shape=(height, width, channels), dtype=np.uint8, buffer=rows)
    if channels == 3:
        return img
    alpha = img[..., 3:].astype(np.uint16)
    return ((img[..., :3] * alpha + 255 * (255 - alpha) + 127) // 255).astype(np.uint8)


def write_png(path: str | Path, img: Frame) -> None:
    h, w = img.shape[:2]
    raw = b"".join(b"\x00" + img[y].tobytes() for y in range(h))

    def chunk(tag: bytes, body: bytes) -> bytes:
        c = struct.pack(">I", len(body)) + tag + body
        return c + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
    Path(path).write_bytes(png)


def write_solid_png(path: str | Path, w: int, h: int, rgb: RGB = (255, 0, 0), pattern: bool = True) -> None:
    img: Frame = np.zeros((h, w, 3), dtype=np.uint8)
    img[:, :] = tuple(rgb)
    if pattern:
        img[: h // 2, : w // 2] = (0, 0, 255)
        img[h // 2 :, w // 2 :] = (0, 160, 0)
    write_png(path, img)


def region(img: Frame, x0: float, y0: float, x1: float, y1: float) -> Frame:
    return img[max(0, int(y0)) : int(y1), max(0, int(x0)) : int(x1)]


def count_color(img: Frame, rgb: RGB, tol: int = 40) -> int:
    d = np.abs(img.astype(int) - np.array(rgb, dtype=int)).sum(axis=2)
    return int((d <= tol).sum())


def frame_diff(a: Frame, b: Frame, thresh: int = 24) -> int:
    d = np.abs(a.astype(int) - b.astype(int)).sum(axis=2)
    return int((d > thresh).sum())


def bbox_of_mask(mask: npt.NDArray[np.bool_]) -> Rect | None:
    ys, xs = mask.nonzero()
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
    pts: list[Pt]
    attrs: dict[str, str]
    layer: int = 0
    page: int = 0

    @property
    def bbox(self) -> tuple[float, float, float, float]:
        xs = [p[0] for p in self.pts]
        ys = [p[1] for p in self.pts]
        return min(xs), min(ys), max(xs), max(ys)


@dataclass
class ShapeItem:
    """A live shape (<shape>, file format 7). Closed kinds have a frame, linear kinds (line, arrow) points."""

    id: str
    kind: str
    color: str
    width: float
    fill: str | None
    attrs: dict[str, str]
    x: float = 0.0           # frame centre (closed kinds)
    y: float = 0.0
    w: float = 0.0
    h: float = 0.0
    angle: float = 0.0
    pts: list[Pt] = field(default_factory=lambda: list[Pt]())   # linear kinds
    heads: tuple[str, str] = ("none", "none")                    # start, end (linear kinds)
    layer: int = 0
    page: int = 0
    label: str | None = None                                     # <label> text, None without a label
    label_attrs: dict[str, str] = field(default_factory=lambda: dict[str, str]())

    @property
    def closed(self) -> bool:
        return self.kind in ("rectangle", "diamond", "ellipse")

    @property
    def bbox(self) -> tuple[float, float, float, float]:
        """Axis-aligned box of the frame (unrotated) or of the points."""
        if self.closed:
            return self.x - self.w / 2, self.y - self.h / 2, self.x + self.w / 2, self.y + self.h / 2
        xs = [p[0] for p in self.pts]
        ys = [p[1] for p in self.pts]
        return min(xs), min(ys), max(xs), max(ys)


@dataclass
class TextItem:
    font: str
    size: float
    color: str
    x: float
    y: float
    text: str
    attrs: dict[str, str]
    page: int = 0
    layer: int = 0


@dataclass
class ImageItem:
    left: float
    top: float
    right: float
    bottom: float
    attrs: dict[str, str]
    page: int = 0
    layer: int = 0

    @property
    def w(self) -> float:
        return self.right - self.left

    @property
    def h(self) -> float:
        return self.bottom - self.top


class LayerData(TypedDict):
    strokes: list[Stroke]
    shapes: list[ShapeItem]
    texts: list[TextItem]
    images: list[ImageItem]
    name: str | None


class PageData(TypedDict):
    width: float
    height: float
    bg: dict[str, str]
    layers: list[LayerData]


@dataclass
class Doc:
    pages: list[PageData] = field(default_factory=lambda: list[PageData]())
    path: str = ""

    @property
    def strokes(self) -> list[Stroke]:
        return [s for p in self.pages for layer in p["layers"] for s in layer["strokes"]]

    @property
    def shapes(self) -> list[ShapeItem]:
        return [s for p in self.pages for layer in p["layers"] for s in layer["shapes"]]

    @property
    def texts(self) -> list[TextItem]:
        return [s for p in self.pages for layer in p["layers"] for s in layer["texts"]]

    @property
    def images(self) -> list[ImageItem]:
        return [s for p in self.pages for layer in p["layers"] for s in layer["images"]]


def read_shape(node: ET.Element, layer: int, page: int) -> ShapeItem:
    def num(name: str) -> float:
        return float(node.get(name) or 0)

    nums = [float(v) for v in (node.findtext("points") or "").split()]
    heads = (node.get("heads") or "none none").split()
    lab = node.find("label")
    return ShapeItem(node.get("id", ""), node.get("kind", ""), node.get("color", ""), num("width"), node.get("fill"),
                     dict(node.attrib), num("x"), num("y"), num("w"), num("h"), num("angle"),
                     [(nums[i], nums[i + 1]) for i in range(0, len(nums) - 1, 2)],
                     (heads[0], heads[-1]), layer, page,
                     None if lab is None else (lab.text or ""), {} if lab is None else dict(lab.attrib))


def xopp_xml(path: str | Path) -> bytes:
    """The XML of a document: a ZIP (PDF embedded), gzip or plain .xopp / .xoj."""
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as z:
            return z.read("content.xml")
    raw = Path(path).read_bytes()
    try:
        return gzip.decompress(raw)
    except gzip.BadGzipFile:
        return raw


def read_xopp(path: str | Path) -> Doc:
    root = ET.fromstring(xopp_xml(path))
    doc = Doc(path=str(path))
    for pi, pnode in enumerate(root.findall("page")):
        bg = pnode.find("background")
        page: PageData = {
            "width": float(pnode.get("width") or 0),
            "height": float(pnode.get("height") or 0),
            "bg": dict(bg.attrib) if bg is not None else {},
            "layers": [],
        }
        for li, lnode in enumerate(pnode.findall("layer")):
            layer: LayerData = {"strokes": [], "shapes": [], "texts": [], "images": [], "name": lnode.get("name")}
            for s in lnode.findall("stroke"):
                widths = (s.get("width") or "0").split()
                nums = [float(v) for v in (s.text or "").split()]
                pts = [(nums[i], nums[i + 1]) for i in range(0, len(nums) - 1, 2)]
                layer["strokes"].append(Stroke(s.get("tool", "pen"), s.get("color", ""), float(widths[0]), pts,
                                               dict(s.attrib), li, pi))
            for sh in lnode.findall("shape"):
                layer["shapes"].append(read_shape(sh, li, pi))
            for t in lnode.findall("text"):
                layer["texts"].append(TextItem(t.get("font", ""), float(t.get("size", 0)), t.get("color", ""),
                                               float(t.get("x", 0)), float(t.get("y", 0)), t.text or "",
                                               dict(t.attrib), pi, li))
            for i in lnode.findall("image"):
                layer["images"].append(ImageItem(float(i.get("left", 0)), float(i.get("top", 0)),
                                                 float(i.get("right", 0)), float(i.get("bottom", 0)),
                                                 dict(i.attrib), pi, li))
            page["layers"].append(layer)
        doc.pages.append(page)
    return doc


class StrokeSpec(TypedDict, total=False):
    """A stroke of a generated fixture document."""

    page: int
    layer: int
    tool: str
    color: str
    width: float
    pts: Sequence[Pt]


class ImageSpec(TypedDict, total=False):
    """An image of a generated fixture document (``file`` is read and embedded)."""

    page: int
    layer: int
    file: Required[str | Path]
    x: Required[float]
    y: Required[float]
    w: Required[float]
    h: Required[float]


def write_xopp(path: str | Path, pages: int = 1, width: float = 595.275590551181, height: float = 841.889763779528,
               bg: str = "solid:#ffffffff:plain", strokes: Sequence[StrokeSpec] = (),
               pdf: str | Path | None = None, layers: int = 1, images: Sequence[ImageSpec] = ()) -> None:
    """Create a minimal fixture document."""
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
        for layer in range(layers):
            ns.append("<layer>")
            for s in strokes:
                if s.get("page", 0) == p and s.get("layer", 0) == layer:
                    pts = " ".join(f"{x:.2f} {y:.2f}" for x, y in s.get("pts", ()))
                    ns.append(
                        f'<stroke tool="{s.get("tool", "pen")}" color="{s.get("color", "#000000ff")}" '
                        f'width="{s.get("width", 1.41)}">{pts}</stroke>'
                    )
            for im in images:
                if im.get("page", 0) == p and im.get("layer", 0) == layer:
                    data = base64.b64encode(Path(im["file"]).read_bytes()).decode()
                    ns.append(f'<image left="{im["x"]}" top="{im["y"]}" right="{im["x"] + im["w"]}" '
                              f'bottom="{im["y"] + im["h"]}">{data}</image>')
            ns.append("</layer>")
        ns.append("</page>")
    ns.append("</xournal>")
    with gzip.open(path, "wb") as f:
        f.write("\n".join(ns).encode())


def make_pdf(path: str | Path, pages: int = 2, texts: Sequence[str] | None = None,
             links: Sequence[tuple[int, tuple[int, int, int, int], int | str]] = ()) -> None:
    """Hand-written minimal PDF (Helvetica text, 612x792) - no external dependencies.

    links: (page index, (x1, y1, x2, y2) in PDF points from the bottom left, target) where target is a page index
    (internal link) or a URI string.
    """
    texts = texts or [f"E2E PDF page {i + 1}" for i in range(pages)]
    objs: list[bytes] = []
    objs.append(b"<< /Type /Catalog /Pages 2 0 R >>")
    kids = " ".join(f"{3 + 2 * i} 0 R" for i in range(pages))
    objs.append(f"<< /Type /Pages /Kids [{kids}] /Count {pages} >>".encode())
    fontobj = 3 + 2 * pages
    annot_nums: dict[int, list[int]] = {}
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
    for _pg, (x1, y1, x2, y2), target in links:
        if isinstance(target, int):
            action = f"/Dest [{3 + 2 * target} 0 R /XYZ null null null]"
        else:
            action = f"/A << /S /URI /URI ({target}) >>"
        objs.append(f"<< /Type /Annot /Subtype /Link /Rect [{x1} {y1} {x2} {y2}] /Border [0 0 0] {action} >>"
                    .encode())
    out = bytearray(b"%PDF-1.4\n")
    offs: list[int] = []
    for i, o in enumerate(objs):
        offs.append(len(out))
        out += f"{i + 1} 0 obj\n".encode() + o + b"\nendobj\n"
    xref = len(out)
    out += f"xref\n0 {len(objs) + 1}\n0000000000 65535 f \n".encode()
    for o in offs:
        out += f"{o:010d} 00000 n \n".encode()
    out += f"trailer\n<< /Size {len(objs) + 1} /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n".encode()
    Path(path).write_bytes(bytes(out))


def make_gif(path: str | Path, frames: int = 4, size: int = 96) -> bool:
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

    def __init__(self, binary: str, env: Mapping[str, str], w: int = SCREEN_W, h: int = SCREEN_H) -> None:
        self.proc = subprocess.Popen(
            [binary, "-W", str(w), "-H", str(h)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, env=dict(env), text=True, bufsize=1)
        assert self.proc.stdin is not None and self.proc.stdout is not None and self.proc.stderr is not None
        self.stdin: IO[str] = self.proc.stdin
        self.stdout: IO[str] = self.proc.stdout
        line = self.stdout.readline().strip()
        if line != "ready":
            err = self.proc.stderr.read() if self.proc.poll() is not None else ""
            raise RuntimeError(f"xopp-inject did not become ready: {line!r} {err}")
        self.lock = threading.Lock()

    def cmd(self, line: str) -> None:
        with self.lock:
            self.stdin.write(line + "\n")
            self.stdin.flush()
            r = self.stdout.readline().strip()
        if r != "ok":
            raise RuntimeError(f"inject '{line}' -> {r!r}")

    def close(self) -> None:
        try:
            self.cmd("quit")
        except Exception:
            pass
        try:
            self.proc.wait(timeout=2)
        except Exception:
            self.proc.kill()


# niri, nested in cage, for fractional scales: cage has no wp_fractional_scale_v1, so under it GTK renders a 1.25 output
# at 2 and lets the compositor scale down. Local use only (XOPP_E2E_NESTED_NIRI=1).
NESTED_NIRI_CONFIG = """
output "winit" { scale 1; }
animations { off; }
layout { gaps 0; focus-ring { off; }; border { off; }; }
prefer-no-csd
hotkey-overlay { skip-at-startup; }
window-rule { open-maximized true; }
"""


# ----------------------------------------------------------------------------------------------------------------
# Session: private D-Bus + cage + capture
# ----------------------------------------------------------------------------------------------------------------
class Session:
    def __init__(self, build_dir: Path, art_dir: Path, video: bool = True, fps: int = 20,
                 renderer: str | None = None, inject: str | None = None, log_dir: Path | None = None) -> None:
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
        self.base_env: dict[str, str] = {k: v for k, v in os.environ.items() if k not in
                                         ("WAYLAND_DISPLAY", "DISPLAY", "DBUS_SESSION_BUS_ADDRESS", "XDG_SESSION_TYPE")}
        self.base_env.update(XDG_RUNTIME_DIR=str(self.rt), GDK_BACKEND="wayland", NO_AT_BRIDGE="1",
                             LC_ALL="C.UTF-8", LANG="C.UTF-8", LANGUAGE="C",
                             GSETTINGS_BACKEND="memory", GTK_USE_PORTAL="0", GIO_USE_VFS="local",
                             GIO_USE_VOLUME_MONITOR="unix")
        self.procs: list[subprocess.Popen[str] | subprocess.Popen[bytes]] = []
        self.frame: Frame | None = None
        self.frame_seq = 0
        self.frame_t0 = 0.0
        self.frame_lock = threading.Condition()
        self.stop_capture = threading.Event()
        self.ffmpeg: subprocess.Popen[bytes] | None = None
        self.cap_thread: threading.Thread | None = None
        self.cage_log: IO[bytes] | None = None
        self.inj: Injector | None = None
        self.t_start = time.monotonic()
        self.markers: list[tuple[float, str]] = []
        self.output_scale = 1.0
        # logical output size (set_output_size); frames and pointer coordinates use it
        self.output_w, self.output_h = SCREEN_W, SCREEN_H
        # XOPP_E2E_NESTED_NIRI=1: run the app in a niri nested in cage, for real fractional scales (see set_output_scale)
        self.nested_niri = os.environ.get("XOPP_E2E_NESTED_NIRI") == "1"
        self.host_inj: Injector | None = None

    # -- lifecycle ----------------------------------------------------------------------------------------------
    def start(self) -> None:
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
        assert bus.stdout is not None
        addr = bus.stdout.readline().strip()
        if not addr:
            raise RuntimeError("dbus-daemon failed to start")
        self.base_env["DBUS_SESSION_BUS_ADDRESS"] = addr
        # compositor
        cenv = dict(self.base_env, WLR_BACKENDS="headless", WLR_LIBINPUT_NO_DEVICES="1")
        if os.environ.get("XOPP_E2E_WLR_RENDERER"):
            cenv["WLR_RENDERER"] = os.environ["XOPP_E2E_WLR_RENDERER"]
        self.cage_log = open(self.log_dir / "cage.log", "wb")
        client = ["sleep", "86400"]
        if self.nested_niri:
            cfg = self.rt / "niri.kdl"
            cfg.write_text(NESTED_NIRI_CONFIG)
            client = ["env", "WAYLAND_DISPLAY=wayland-0", "niri", "-c", str(cfg)]
        cage = subprocess.Popen(["cage", "-d", "--", *client], env=cenv, stdout=self.cage_log,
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
        if self.nested_niri:
            self.host_inj = Injector(self.inject_bin or str(self.build_dir / "e2e" / "xopp-inject"), self.base_env)
            nested = self.rt / "wayland-1"
            while not nested.exists() or not list(self.rt.glob("niri.*.sock")):
                if cage.poll() is not None or time.monotonic() - t0 > 20:
                    raise RuntimeError("nested niri did not start; see " + str(self.log_dir / "cage.log"))
                time.sleep(0.05)
            self.base_env["WAYLAND_DISPLAY"] = "wayland-1"
            self.base_env["NIRI_SOCKET"] = str(next(self.rt.glob("niri.*.sock")))
            time.sleep(0.3)
        self.inj = Injector(self.inject_bin or str(self.build_dir / "e2e" / "xopp-inject"), self.base_env)
        self._start_capture()
        self.fresh_frame()  # prime

    def inject(self, line: str) -> None:
        """Send one command to the input injector (after start())."""
        assert self.inj is not None, "Session.start() was not called"
        self.inj.cmd(line)

    def set_output_scale(self, scale: float) -> None:
        """Give the headless output `scale` and a mode of SCREEN_W x SCREEN_H * scale device pixels.

        The logical layout (and so every UI coordinate and the pointer) stays SCREEN_W x SCREEN_H; frames grabbed from
        then on are in device pixels. A scenario that changes the scale gets it reset to 1 when it ends."""
        size = f"{round(SCREEN_W * scale)} {round(SCREEN_H * scale)}"
        if self.host_inj is None:
            self.inject(f"output {size} {scale:g}")
            self.inject("sync")
        else:
            # cage's output becomes the nested niri's window, hence its output; niri then applies the scale
            self.host_inj.cmd(f"output {size} 1")
            self.host_inj.cmd("sync")
            subprocess.run(["niri", "msg", "output", "winit", "scale", f"{scale:g}"], env=self.base_env, check=True,
                           capture_output=True, timeout=10)
            self.inject("sync")
            time.sleep(0.3)
        self.output_scale = scale
        self.output_w, self.output_h = SCREEN_W, SCREEN_H

    def set_output_size(self, w: int, h: int = SCREEN_H) -> None:
        """Give the headless output a w x h mode at scale 1: the app window (fullscreen under cage) gets that size.

        Frames are then w x h; pointer coordinates stay in output pixels (T.move maps them to the injector's extent).
        A scenario that changes the size gets it reset when it ends."""
        assert self.host_inj is None, "set_output_size is not supported with XOPP_E2E_NESTED_NIRI"
        self.inject(f"output {w} {h} 1")
        self.inject("sync")
        self.output_w, self.output_h = w, h

    def _start_capture(self) -> None:
        if self.video:
            vpath = self.log_dir / "e2e-raw.mp4"
            self.ffmpeg = subprocess.Popen(
                ["ffmpeg", "-y", "-loglevel", "error", "-use_wallclock_as_timestamps", "1", "-f", "image2pipe",
                 "-c:v", "ppm", "-i", "-", "-vf", f"fps={self.fps},format=yuv420p", "-c:v", "libx264", "-preset",
                 "veryfast", "-crf", "23", "-movflags", "+faststart", str(vpath)],
                stdin=subprocess.PIPE, stderr=subprocess.DEVNULL)
        self.cap_thread = threading.Thread(target=self._capture_loop, daemon=True)
        self.cap_thread.start()

    def _capture_loop(self) -> None:
        period = 1.0 / self.fps
        while not self.stop_capture.is_set():
            t0 = time.monotonic()
            try:
                out = subprocess.run(["grim", "-c", "-t", "ppm", "-"], env=self.base_env, capture_output=True,
                                     timeout=10).stdout
                if out:
                    img = parse_ppm(out)
                    if img.shape[:2] != (SCREEN_H, SCREEN_W):
                        small = np.ascontiguousarray(resample_nearest(img, SCREEN_W, SCREEN_H))
                        out = f"P6\n{SCREEN_W} {SCREEN_H}\n255\n".encode() + small.tobytes()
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

    def fresh_frame(self, timeout: float = 15.0) -> Frame:
        """A frame whose capture started after this call. Longer than the capture's own timeout (grim, 10 s)."""
        t = time.monotonic()
        with self.frame_lock:
            fresh = self.frame_lock.wait_for(lambda: self.frame is not None and self.frame_t0 >= t, timeout)
            if not fresh or self.frame is None:
                raise RuntimeError(f"no new frame captured within {timeout:g} s")
            return self.frame.copy()

    def mark(self, label: str) -> None:
        self.markers.append((time.monotonic() - self.t_start, label))

    def stop(self) -> None:
        self.stop_capture.set()
        try:
            if self.cap_thread is not None:
                self.cap_thread.join(timeout=5)
        except Exception:
            pass
        if self.ffmpeg and self.ffmpeg.stdin:
            try:
                self.ffmpeg.stdin.close()
                self.ffmpeg.wait(timeout=60)
            except Exception:
                self.ffmpeg.kill()
        for inj in (self.inj, self.host_inj):
            try:
                if inj is not None:
                    inj.close()
            except Exception:
                pass
        for p in reversed(self.procs):
            try:
                p.terminate()
                p.wait(timeout=3)
            except Exception:
                p.kill()
        shutil.rmtree(self.rt, ignore_errors=True)

    # -- clipboard helpers -------------------------------------------------------------------------------------
    def set_clipboard(self, text: str) -> None:
        # wl-copy stays behind to serve the selection (its output must not be captured) until something else is copied
        subprocess.run(["wl-copy", "--", text], env=self.base_env, stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL, timeout=5, check=True)

    def clipboard(self) -> str:
        r = subprocess.run(["wl-paste", "--no-newline"], env=self.base_env, capture_output=True, text=True, timeout=5)
        return r.stdout

    # -- dbus helpers ------------------------------------------------------------------------------------------
    def gdbus(self, args: Sequence[str], timeout: float = 5) -> tuple[int, str, str]:
        r = subprocess.run(["gdbus", *args], env=self.base_env, capture_output=True, text=True, timeout=timeout)
        return r.returncode, r.stdout.strip(), r.stderr.strip()


# ----------------------------------------------------------------------------------------------------------------
# Test context
# ----------------------------------------------------------------------------------------------------------------
class CheckFailed(Exception):
    pass


class CheckRecord(TypedDict):
    ok: bool
    msg: str
    detail: str


Status: TypeAlias = Literal["PASS", "FAIL", "ERROR", "SKIP"]


@dataclass
class Result:
    name: str
    group: str
    status: Status = "PASS"
    checks: list[CheckRecord] = field(default_factory=lambda: list[CheckRecord]())
    shots: list[tuple[str, str]] = field(default_factory=lambda: list[tuple[str, str]]())
    seconds: float = 0.0
    error: str = ""
    t_start: float = 0.0
    t_end: float = 0.0
    notes: list[str] = field(default_factory=lambda: list[str]())


# Settings the harness (or a scenario) writes into settings.xml. Values are the strings the file stores.
AppSettings = TypedDict("AppSettings", {
    "selectionBorderColor": str,
    "autosaveEnabled": str, "autosaveTimeout": str, "autoloadMostRecent": str, "autoloadPdfXoj": str, "disableAudio": str,
    "defaultSaveName": str, "showSidebar": str, "sidebarOnRight": str, "sidebarWidth": str, "maximized": str,
    "mainWndWidth": str, "mainWndHeight": str, "selectedToolbar": str, "defaultViewModeAttributes": str, "themeVariant": str,
    "pluginEnabled": str, "font": str, "tools.current": str, "latexSettings.globalTemplatePath": str,
    "latexSettings.sourceViewThemeId": str, "latexSettings.useExternalEditor": str,
    "latexSettings.externalEditorCmd": str, "pageTemplate": str,
}, total=False)


class T:
    """Context handed to every scenario; owns one app instance."""

    def __init__(self, sess: Session, name: str, group: str, shot_dir: Path, work_dir: Path) -> None:
        self.sess = sess
        self.res = Result(name, group)
        self.shot_dir = shot_dir
        self.work = work_dir
        shot_dir.mkdir(parents=True, exist_ok=True)
        work_dir.mkdir(parents=True, exist_ok=True)
        self.app: subprocess.Popen[bytes] | None = None
        self._ended_app: subprocess.Popen[bytes] | None = None  # whose end has been looked at
        self.app_log: IO[bytes] | None = None
        self.doc_path: Path = work_dir / "doc.xopp"
        self.mods_down: list[str] = []
        self._nshot = 0
        self.xdg = work_dir / "xdg"
        self.page_rect: Rect | None = None
        self.page_w: float | None = None
        self.last_before: Frame | None = None
        self.t_launch = 0.0
        self.layout = KEYBOARD

    # -- bookkeeping --------------------------------------------------------------------------------------------
    def check(self, cond: object, msg: str, detail: str = "") -> bool:
        ok = bool(cond)
        self.res.checks.append({"ok": ok, "msg": msg, "detail": detail})
        if not ok:
            self.res.status = "FAIL" if self.res.status != "ERROR" else "ERROR"
        return ok

    def note(self, msg: str) -> None:
        self.res.notes.append(msg)

    def snap(self, label: str = "shot", img: Frame | None = None) -> Path:
        img = self.sess.fresh_frame() if img is None else img
        self._nshot += 1
        p = self.shot_dir / f"{self._nshot:02d}-{re.sub(r'[^A-Za-z0-9_.-]+', '_', label)}.png"
        write_png(p, img)
        self.res.shots.append((label, str(p.relative_to(self.sess.art))))
        return p

    # -- app lifecycle ------------------------------------------------------------------------------------------
    def settings_xml(self, extra: AppSettings | None = None) -> str:
        props: dict[str, str] = {
            # The frame of the current page. The default is the blue of the dialogs' main button; scenarios look for both.
            "selectionBorderColor": str(0xFFFF0000),
            "autosaveEnabled": "false",
            "autoloadMostRecent": "false",
            "autoloadPdfXoj": "false",
            "disableAudio": "true",
            "defaultSaveName": "e2e",
            "showSidebar": "false",
            "maximized": "true",
            # A fresh config starts with Smart Select. Most scenarios draw right away, so they start with the pen like
            # a returning user would; pass "tools.current": "" for a first start.
            "tools.current": "pen",
            # The scenarios' text boxes were measured with Sans; pass "font": "" for the program's own default
            "font": "Sans",
        }
        if extra:
            props.update(cast(Mapping[str, str], extra))
        current = props.pop("tools.current", "")
        font = props.pop("font", "")
        body = "\n".join(f'  <property name="{k}" value="{v}"/>' for k, v in props.items())
        if font:
            body += f'\n  <property name="font" font="{font}" size="12"/>'
        if current:
            body += f'\n  <data name="tools">\n    <attribute name="current" value="{current}" type="string"/>\n  </data>\n'.rstrip("\n")
        return f'<?xml version="1.0" encoding="UTF-8"?>\n<settings>\n{body}\n</settings>\n'

    def launch(self, doc: str | Path | None = None, args: Sequence[str] = (), settings: AppSettings | None = None,
               wait: bool = True, extra_env: Mapping[str, str] | None = None, plugins: Sequence[str] | None = None,
               timeout: float = 40, keep_settings: bool = False, layout: Layout | None = None) -> subprocess.Popen[bytes]:
        """Start a fresh xournalpp with throw-away XDG dirs. Returns once the window is mapped.

        layout: toolbar layout to start with (default: the shipped "Keyboard" layout)."""
        for sub in ("config", "data", "cache", "state"):
            (self.xdg / sub).mkdir(parents=True, exist_ok=True)
        cfg = self.xdg / "config" / "xournalpp"
        cfg.mkdir(parents=True, exist_ok=True)
        s: AppSettings = {**(settings or {})}
        if plugins:
            s["pluginEnabled"] = ",".join(str(self.sess.build_dir / "plugins" / pl) for pl in plugins)
        self.layout = layout or KEYBOARD
        if layout is not None:
            s["selectedToolbar"] = layout.name
        if not keep_settings:
            (cfg / "settings.xml").write_text(self.settings_xml(s))
        # Only "Print to File" in the print dialog: without this GTK also lists the printers of the machine which runs the
        # suite, which come up at any time, and a click meant for the file printer could print on paper
        (self.xdg / "config" / "gtk-4.0").mkdir(exist_ok=True)
        (self.xdg / "config" / "gtk-4.0" / "settings.ini").write_text("[Settings]\ngtk-print-backends=file\n")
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
        self.check_app_exit()  # the instance this one replaces
        self.app_log = open(self.work / "app.log", "wb")
        before = self.sess.fresh_frame()
        self.app = subprocess.Popen(cmd, env=env, cwd=str(self.work), stdout=self.app_log, stderr=subprocess.STDOUT)
        self.t_launch = time.monotonic()
        if wait:
            self.wait_window(before, timeout)
        return self.app

    def wait_window(self, baseline: Frame, timeout: float = 40) -> None:
        assert self.app is not None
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

    def check_app_exit(self) -> None:
        """Fail the scenario if the application was ended by a signal which the scenario did not send itself."""
        app = self.app
        if app is None or app is self._ended_app:
            return
        code = app.poll()
        if code is None:
            return
        self._ended_app = app
        if code < 0:
            self.check(False, "the application did not crash", f"ended by signal {-code}; see app.log")

    def kill_app(self, hard: bool = False) -> None:
        """Stop the application: SIGTERM, or SIGKILL (no chance to clean up) with hard=True."""
        self.check_app_exit()
        if self.app and self.app.poll() is None:
            if hard:
                self.app.kill()
            else:
                self.app.terminate()
            try:
                self.app.wait(timeout=5)
            except Exception:
                self.app.kill()
                self.app.wait(timeout=5)
            self._ended_app = self.app

    def wait_exit(self, timeout: float = 8) -> bool:
        assert self.app is not None
        try:
            self.app.wait(timeout=timeout)
            return True
        except subprocess.TimeoutExpired:
            return False

    # -- screen ---------------------------------------------------------------------------------------------------
    def frame(self) -> Frame:
        return self.sess.fresh_frame()

    def set_output_scale(self, scale: float) -> None:
        """HiDPI: see Session.set_output_scale. Call before start()/launch() so the app maps at that scale."""
        self.sess.set_output_scale(scale)

    def set_output_size(self, w: int, h: int = SCREEN_H) -> None:
        """A narrower or shorter window: see Session.set_output_size."""
        self.sess.set_output_size(w, h)

    def settle(self, timeout: float = 4.0, quiet: float = 0.25, max_diff: int = 30,
               until: Callable[[Frame], bool] | None = None) -> Frame:
        """Wait until the screen stops changing for `quiet` seconds (caret blink tolerated via max_diff px).

        A busy machine can need longer than `quiet` to show the first effect of a key or click: the screen stands still
        before it changes. Give `until`, what the screen has to show in the end, wherever a check follows: then up to
        15 more seconds go by before that, and the check judges the frame which is returned."""
        self.wait_until_answering()
        if until is not None:
            self.wait_for(lambda: until(self.frame()), 15, what="the expected screen")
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

    def wait_for(self, pred: Callable[[], object], timeout: float = 8.0, interval: float = 0.1,
                 what: str = "condition") -> bool:
        """Poll `pred` until it is truthy (exceptions count as false). `what` only documents the call site."""
        t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            try:
                v = pred()
            except Exception:
                v = None
            if v:
                return True
            time.sleep(interval)
        return False

    def find_page(self, img: Frame | None = None) -> Rect | None:
        """Locate the page (white rectangle) in the canvas area. Returns (x0, y0, x1, y1), inclusive pixels."""
        img = self.frame() if img is None else img
        cv = img[CANVAS_Y0:CANVAS_Y1, CANVAS_X0:]       # skips the header bar, the status line and the colour palette
        white = (cv[..., 0] > 250) & (cv[..., 1] > 250) & (cv[..., 2] > 250)
        rows = white.sum(axis=1)
        if rows.max() < 40:
            return None
        mask = rows >= 40
        # Pick the largest contiguous vertical run so a light-mode floating StyleBar tab (~40 px) never beats the page,
        # even when the page is narrower than the StyleBar tab (e.g. 300 px in gallery_narrow).
        best_start, best_end = 0, 0
        i = 0
        n = len(mask)
        while i < n:
            if mask[i]:
                j = i
                while j < n and mask[j]:
                    j += 1
                if (j - i) > (best_end - best_start):
                    best_start, best_end = i, j
                i = j
            else:
                i += 1
        if best_end <= best_start:
            return None
        cols = white[best_start:best_end].sum(axis=0)
        if cols.max() < 1:
            return None
        xs = (cols >= 0.5 * cols.max()).nonzero()[0]
        # a page taller than the viewport is clipped at the canvas edge
        self.page_rect = (int(xs.min()) + CANVAS_X0, best_start + CANVAS_Y0,
                          int(xs.max()) + CANVAS_X0, best_end - 1 + CANVAS_Y0)
        return self.page_rect

    def page(self, img: Frame | None = None) -> Rect:
        """find_page() that fails the scenario when no page is visible."""
        r = self.find_page(img)
        assert r is not None, "page not visible"
        return r

    def pt(self, x: float, y: float) -> Point:
        """Page coordinates (pt) -> screen pixel, assuming zoom 100% (1 px == 1 pt) and the cached page origin."""
        assert self.page_rect is not None, "no page located: call find_page() first"
        x0, y0 = self.page_rect[0], self.page_rect[1]
        return int(round(x0 + x * self.scale)), int(round(y0 + y * self.scale))

    @property
    def scale(self) -> float:
        if not self.page_rect or not self.page_w:
            return 1.0
        return (self.page_rect[2] - self.page_rect[0] + 1) / self.page_w

    def start(self, width: float = 800, height: float = 480, pages: int = 1, strokes: Sequence[StrokeSpec] = (),
              doc_name: str = "doc.xopp", pdf: str | Path | None = None, images: Sequence[ImageSpec] = (),
              settings: AppSettings | None = None, plugins: Sequence[str] | None = None, layout: Layout | None = None,
              keep_settings: bool = False) -> Path:
        """Fixture document + launch + locate page. The page fits the 1280x720 viewport at 100% zoom."""
        self.page_w = width
        p = self.fixture(doc_name, pages=pages, width=width, height=height, strokes=strokes, pdf=pdf, images=images)
        self.launch(p, settings=settings, plugins=plugins, layout=layout, keep_settings=keep_settings)
        self.park_pointer()
        self.settle()
        self.find_page()
        return p

    def park_pointer(self) -> None:
        # the same distance from the right edge in a narrower window (set_output_size)
        self.move(PARK[0] - (SCREEN_W - self.sess.output_w), PARK[1])
        time.sleep(0.05)

    # -- input ----------------------------------------------------------------------------------------------------
    def move(self, x: float, y: float) -> None:
        w, h = self.sess.output_w, self.sess.output_h
        if (w, h) != (SCREEN_W, SCREEN_H):
            # the injector maps its SCREEN_W x SCREEN_H extent onto the output
            x, y = x * SCREEN_W / w, y * SCREEN_H / h
        self.sess.inject(f"m {int(x)} {int(y)}")

    def down(self, btn: str = "left") -> None:
        self.sess.inject(f"b {btn} 1")

    def up(self, btn: str = "left") -> None:
        self.sess.inject(f"b {btn} 0")

    def click(self, x: float, y: float, btn: str = "left", count: int = 1, gap: float = 0.06) -> None:
        self.move(x, y)
        time.sleep(0.03)
        for i in range(count):
            self.down(btn)
            time.sleep(0.03)
            self.up(btn)
            if i + 1 < count:
                time.sleep(gap)
        self.sess.inject("sync")

    def drag(self, pts: Sequence[tuple[float, float]], btn: str = "left", step: float = 4.0, delay: float = 0.008,
             hold_after: float = 0.05, mods: Sequence[str] = ()) -> int:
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
        self.sess.inject("sync")
        self.settle(timeout=2, quiet=0.15)
        return n_samples

    def draw(self, pts_pt: Sequence[tuple[float, float]], btn: str = "left", step: float = 4.0, delay: float = 0.008,
             hold_after: float = 0.05, mods: Sequence[str] = ()) -> int:
        """drag() along a polyline given in page-point coordinates (see pt())."""
        return self.drag([self.pt(x, y) for x, y in pts_pt], btn=btn, step=step, delay=delay,
                         hold_after=hold_after, mods=mods)

    def scroll(self, dy: int = 0, dx: int = 0) -> None:
        if dy:
            self.sess.inject(f"s v {dy}")
        if dx:
            self.sess.inject(f"s h {dx}")
        self.sess.inject("sync")

    def key(self, name: str, mods: Sequence[str] = ()) -> None:
        """Tap a key, e.g. key('p'), key('s', ['ctrl']), key('Return')."""
        for m in mods:
            self.mod_down(m)
        self.sess.inject(f"k {name}")
        for m in reversed(mods):
            self.mod_up(m)
        self.sess.inject("sync")
        time.sleep(0.04)

    def combo(self, spec: str) -> None:
        """combo('ctrl+shift+p')"""
        parts = spec.split("+")
        mods, key = parts[:-1], parts[-1]
        self.key(key, mods)

    def mod_down(self, m: str) -> None:
        self.sess.inject(f"kd {MOD_KEYS[m.lower()]}")
        time.sleep(0.02)

    def mod_up(self, m: str) -> None:
        self.sess.inject(f"ku {MOD_KEYS[m.lower()]}")
        time.sleep(0.02)

    def type_path(self, path: str | Path) -> None:
        """Replace the whole content of the focused entry with `path` (select-all first)."""
        self.combo("ctrl+a")
        self.type(str(path))

    def type(self, text: str) -> None:
        self.sess.inject("type " + text)
        self.sess.inject("sync")
        time.sleep(0.05)

    # -- the chrome: bare keys, the command palette, pointer targets ----------------------------------------------
    def open_palette(self) -> None:
        """Ctrl+K and wait until the palette's search entry is on screen. Typing before that would send the text to
        the canvas, where bare keys select tools and colours."""
        self.settle(timeout=3, quiet=0.2)
        self.combo("ctrl+k")
        self.wait_for(self.palette_open, 5, what="command palette")
        self.settle(timeout=2, quiet=0.15)

    def search_palette(self, query: str) -> None:
        """Ctrl+K, type `query` and wait until the filtered rows are on screen, so the caller can look at or act on
        them. (Return needs no wait: keys.palette_enter_without_waiting covers that.)"""
        self.open_palette()
        rows = region(self.frame(), *PALETTE_ROWS)
        self.type(query)
        self.wait_for(lambda: frame_diff(rows, region(self.frame(), *PALETTE_ROWS)) > 300, 10, what="filtered commands")
        self.settle(timeout=2, quiet=0.2)

    def command(self, query: str, settle: bool = True) -> None:
        """Run a menu command by name: Ctrl+K, type the query, Enter on the preselected best match."""
        self.search_palette(query)
        self.key("Return")
        if settle:
            self.settle(timeout=3, quiet=0.2)

    def open_window(self, query: str) -> tuple[Frame, bool, Frame]:
        """Run a command that opens a window or dialog and wait until that is on screen (the screen can stand still for
        a while before it comes up). Returns (the frame before, whether it appeared, the settled frame)."""
        before = self.settle()
        self.command(query, settle=False)
        shown = self.wait_for(lambda: not self.palette_open() and frame_diff(before, self.frame()) > 20000, 15,
                              what="window")
        return before, shown, self.settle(timeout=4, quiet=0.5)

    def click_changes(self, at: Point, box: Rect, min_px: int = 300) -> bool:
        """Click and wait until `box` shows something else (a popover or dialog coming or going), then settle. A click
        meant for a popover that is not mapped yet lands on the window below it."""
        before = region(self.frame(), *box).copy()
        self.click(*at)
        changed = self.wait_for(lambda: frame_diff(before, region(self.frame(), *box)) > min_px, 10, what="change")
        self.settle(timeout=3, quiet=0.3)
        return changed

    def file_chooser_open(self) -> bool:
        # The places list has the grey of the empty canvas of the light theme: the white footer tells the two apart
        img = self.frame()
        return (count_color(region(img, *CHOOSER_SIDEBAR), CHOOSER_SIDEBAR_RGB, tol=1) > 25000
                and count_color(region(img, *CHOOSER_FOOTER), (255, 255, 255), tol=1) > 22000)

    def choose_file(self, path: str | Path, save: bool = True) -> None:
        """Wait for the file chooser, replace the text of its location entry with `path`, press Return and wait until
        it is gone. The chooser can be on screen before it listens to the keyboard: what arrived in the entry is copied
        back and compared, and typed again until it is the path. A "save" chooser has its name entry focused, an "open"
        chooser shows its location entry on Ctrl+L."""
        def ready() -> bool:
            name = region(self.frame(), *CHOOSER_NAME)
            return self.file_chooser_open() and (not save or count_color(name, SELECTION_RGB, tol=6) > 300)

        if not self.wait_for(ready, 20, what="file chooser"):
            raise CheckFailed("the file chooser did not come up")

        def typed() -> bool:
            self.sess.set_clipboard("nothing was copied")
            if not save:
                self.combo("ctrl+l")
            self.type_path(path)
            self.combo("ctrl+a")
            self.combo("ctrl+c")
            return self.wait_for(lambda: self.sess.clipboard() == str(path), 1.5, what="the path in the entry")

        if not self.wait_for(typed, 20, what="the typed path"):
            raise CheckFailed(f"the file chooser did not take the path, its entry holds {self.sess.clipboard()!r}")
        self.key("Return")
        if not self.wait_for(lambda: not self.file_chooser_open(), 15, what="file chooser closed"):
            raise CheckFailed("the file chooser did not close")
        self.settle(timeout=4, quiet=0.5)

    def palette_open(self) -> bool:
        """The Ctrl+K palette's search entry (a light grey bar below the header bar) is on screen."""
        return count_color(region(self.frame(), 420, 70, 860, 86), PALETTE_ENTRY_RGB, tol=6) > 3000

    def tool(self, name: str) -> None:
        """Select a tool by its bare key (or, for tools without one, its accelerator or palette command)."""
        if name in TOOL_KEYS:
            self.combo(TOOL_KEYS[name])
        elif name in TOOL_ACCELS:
            self.combo(TOOL_ACCELS[name])
        else:
            self.command(TOOL_COMMANDS[name], settle=False)
        self.settle(timeout=2, quiet=0.12)

    def select_tool(self, kind: str) -> None:
        """Select one of the selection tools: "rect", "region", "object", "smart", "ml_rect" or "ml_region"."""
        if kind in SELECT_ACCELS:
            self.combo(SELECT_ACCELS[kind])
        else:
            self.command(SELECT_COMMANDS[kind], settle=False)
        self.settle(timeout=2, quiet=0.12)
        if self.page_rect is not None:
            self.find_page()

    def color(self, name: str) -> None:
        """Pick a palette colour with its number key (1..9, 0)."""
        self.key(str((COLORS.index(name) + 1) % 10))
        self.settle(timeout=2, quiet=0.12)

    def swatch(self, name: str) -> None:
        """Pick a palette colour by clicking its swatch in the floating palette."""
        self.click(*swatch_point(name))
        self.settle(timeout=2, quiet=0.12)
        self.park_pointer()

    def tb(self, name: str, btn: str = "left", count: int = 1) -> None:
        """Click a header bar button (tool strip, undo/redo, search, sidebar, main menu) of the active layout."""
        x, y = self.layout.strip[name]
        self.click(x, y, btn, count)
        time.sleep(0.08)

    def size(self, name: str) -> None:
        """Pick a stroke width ("very_fine" ... "very_thick") from the header's size popover."""
        bx, by = self.layout.strip["size"]
        self.click(bx, by)
        self.settle(timeout=2, quiet=0.15)
        dx, dy = SIZE_POPOVER[name]
        self.click(bx + dx, by + dy)
        self.settle(timeout=2, quiet=0.15)
        self.park_pointer()

    def dropdown(self, group: str, item: str, arrow: str | None = None) -> None:
        """Open a tool strip dropdown arrow ("shape", "eraser") and click one of its popover entries."""
        self.tb(arrow or f"{group}_dd")
        self.settle(timeout=2, quiet=0.15)
        x, y = DROPDOWN[group][item]
        self.click(x, y)
        self.settle(timeout=2, quiet=0.15)
        self.park_pointer()

    def tool_active(self, name: str) -> bool:
        """True when the strip button shows the 'checked' pill (the pill's tint fills much of the button's box)."""
        x, y = self.layout.strip[name]
        return count_color(self.frame()[y - 17 : y + 18, x - 17 : x + 18], PILL_RGB, tol=30) > 150

    # -- documents ------------------------------------------------------------------------------------------------
    def save(self, timeout: float = 10, via: Literal["shortcut", "palette"] = "shortcut",
             required: bool = True) -> bool:
        """Save in place. via='shortcut' presses Ctrl+S; via='palette' runs "Save" from the command palette.

        A save which writes nothing fails the scenario, so that no later check can pass on the old file. A scenario
        for which that is fine says required=False."""
        before = self.doc_path.stat().st_mtime_ns if self.doc_path.exists() else 0
        if via == "palette":
            self.command("save", settle=False)
        else:
            self.combo("ctrl+s")

        def saved() -> bool:
            return self.doc_path.exists() and self.doc_path.stat().st_mtime_ns != before

        ok = self.wait_for(saved, timeout, what="save")
        if ok:
            # The blocking save job restores action sensitivity and canvas focus only after writing the file, and keys
            # pressed before that are lost
            self.wait_for(self.actions_enabled, timeout, what="actions enabled again")
            self.settle(quiet=0.5)
        elif required:
            self.check(False, "the document was saved", f"{self.doc_path} did not change within {timeout:g} s")
        return ok

    def wait_until_answering(self) -> None:
        """Wait until the main loop of the application answers. While it is busy, the input sent so far is not looked at,
        and a screen which stands still says nothing."""
        if self.alive():
            try:
                self.describe_save()
            except subprocess.TimeoutExpired:
                pass        # the caller's own time limit decides

    def actions_enabled(self) -> bool:
        """Whether the main window takes commands: a blocking job (saving, ...) disables its actions while it runs. Asks
        over D-Bus, as the screen may not show either state yet."""
        return self.describe_save().startswith("((true")

    def describe_save(self) -> str:
        """What the application says over D-Bus about its action "save"; empty if there is no main window."""
        _, names, _ = self.sess.gdbus(["call", "--session", "--dest", "org.freedesktop.DBus", "--object-path",
                                       "/org/freedesktop/DBus", "--method", "org.freedesktop.DBus.ListNames"])
        for name in re.findall(r"'(:[0-9.]+)'", names):      # the application does not own a name of its own
            code, out, _ = self.sess.gdbus(["call", "--session", "--dest", name, "--object-path",
                                            "/com/github/xournalpp/xournalpp/window/1", "--method",
                                            "org.gtk.Actions.Describe", "save"])
            if code == 0:
                return out
        return ""

    def doc(self) -> Doc:
        return read_xopp(self.doc_path)

    def fixture(self, name: str = "doc.xopp", pages: int = 1, width: float = 595.275590551181,
                height: float = 841.889763779528, bg: str = "solid:#ffffffff:plain",
                strokes: Sequence[StrokeSpec] = (), pdf: str | Path | None = None, layers: int = 1,
                images: Sequence[ImageSpec] = ()) -> Path:
        p = self.work / name
        write_xopp(p, pages=pages, width=width, height=height, bg=bg, strokes=strokes, pdf=pdf, layers=layers,
                   images=images)
        return p

    def quit_discard(self) -> None:
        """Ctrl+Q (the caller handles a 'save?' dialog)."""
        self.combo("ctrl+q")


# ----------------------------------------------------------------------------------------------------------------
# registry & runner
# ----------------------------------------------------------------------------------------------------------------
ScenarioFn: TypeAlias = Callable[[T], None]
SCENARIOS: list[tuple[str, str, ScenarioFn]] = []


def scenario(name: str, group: str = "core") -> Callable[[ScenarioFn], ScenarioFn]:
    """Register a scenario function `fn(t: T) -> None` under `name` (e.g. "pen.stroke_saved") in `group`."""

    def deco(fn: ScenarioFn) -> ScenarioFn:
        SCENARIOS.append((name, group, fn))
        return fn

    return deco


def keep_attempt(art: Path, safe: str) -> None:
    """Move the work folder and screenshots of an earlier attempt of this run to attempt-<n>/, so that a retry starts
    clean and the evidence of the failure stays."""
    old = [kind for kind in ("work", "shots") if (art / kind / safe).exists()]
    if not old:
        return
    n = 1
    while any((art / f"attempt-{n}" / kind / safe).exists() for kind in ("work", "shots")):
        n += 1
    for kind in old:
        dest = art / f"attempt-{n}" / kind
        dest.mkdir(parents=True, exist_ok=True)
        (art / kind / safe).rename(dest / safe)


def run_scenario(sess: Session, name: str, group: str, fn: ScenarioFn, art: Path) -> Result:
    safe = name.replace("/", "_")
    # a retry must not find the documents and settings of the failed attempt
    keep_attempt(art, safe)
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
        if sess.output_scale != 1.0 or (sess.output_w, sess.output_h) != (SCREEN_W, SCREEN_H):
            try:
                sess.set_output_scale(1.0)
            except Exception as e:
                t.res.status = "ERROR"
                t.res.error = f"could not reset the output scale: {e}"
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
