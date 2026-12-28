"""The canvas must never show faint lines where render tiles meet, at any output scale.

The page buffer is uploaded as 512 device pixel texture tiles, and pages with active overlays are composited into
128 px canvas tiles. Two ways to get a line where tiles meet:

* a tile edge that is not on the device pixel grid is antialiased, and the background shines through. Snapping in
  widget coordinates is not enough on a fractional scale: the widget itself can start between two device pixels
  (the canvas at y = 54 starts at device pixel 67.5 on a 1.25 output);
* on HiDPI the GPU renderer draws a texture *scale* node into an offscreen at 1x and upscales it: each tile came out
  blurry, with a soft edge that showed as a line. The page is drawn scaled whenever its buffer does not match the
  screen: during the zoom preview, and always on a fractional scale.

A PDF whose pages are one solid fill makes every such line a pixel that differs from the fill. The whole canvas is
scanned, the margins between pages included, after zooming (while the preview of the old zoom is still shown, and
once the page is re-rendered), smooth scrolling and partial repaints (a stroke being drawn and undone, a selection
rectangle being dragged, the pointer over the page). Frames are grabbed in device pixels.

cage has no wp_fractional_scale_v1: on its 1.25 output GTK draws at 2 and cage scales the frame down. Run with
XOPP_E2E_NESTED_NIRI=1 (see test/e2e/README.md) to have GTK draw at 1.25 itself, which is where the canvas origin
falls between device pixels.
"""
import time
from collections.abc import Sequence
from pathlib import Path
from typing import TypeAlias

import numpy as np
import numpy.typing as npt

from e2elib import CANVAS_X0, CANVAS_Y0, CANVAS_Y1, PARK, SCREEN_W, Frame, StrokeSpec, T, scenario

FILL = (90, 140, 190)
TOLERANCE = 3

Mask: TypeAlias = npt.NDArray[np.bool_]
LogicalRect: TypeAlias = tuple[float, float, float, float]  # x0, y0, x1, y1 in logical (pointer) coordinates


def solid_pdf(path: Path, pages: int = 1, slow: int = 0) -> None:
    """`pages` pages of 612x792, each covered by a single solid fill.

    slow: paint the fill again as that many rows x 600 small cells of the same colour, which looks the same but takes
    poppler long enough to render that the canvas shows its scaled preview of the old zoom for a while."""
    stream = b"%.3f %.3f %.3f rg 0 0 612 792 re f" % tuple(c / 255 for c in FILL)
    if slow:
        cell = 792 / slow
        rows = (b" ".join(b"%.2f %.2f 1.02 %.2f re" % (x * 1.02, y * cell, cell) for x in range(600)) + b" f"
                for y in range(slow))
        stream += b"\n" + b"\n".join(rows)
    kids = " ".join(f"{3 + i} 0 R" for i in range(pages))
    content = 3 + pages
    objs = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        f"<< /Type /Pages /Kids [{kids}] /Count {pages} >>".encode(),
        *(f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents {content} 0 R >>".encode()
          for _ in range(pages)),
        b"<< /Length %d >>\nstream\n" % len(stream) + stream + b"\nendstream",
    ]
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
    path.write_bytes(bytes(out))


def _grow_rows(m: Mask, r: int) -> Mask:
    """True wherever a True pixel lies within r rows (sliding window sum over a cumulative sum)."""
    n, w = int(m.shape[0]), int(m.shape[1])
    c: npt.NDArray[np.int32] = np.zeros((n + 1, w), dtype=np.int32)
    c[1:] = m.cumsum(axis=0, dtype=np.int32)
    hi = np.array([min(i + r + 1, n) for i in range(n)], dtype=np.intp)
    lo = np.array([max(i - r, 0) for i in range(n)], dtype=np.intp)
    return (c[hi] - c[lo]) > 0


def _grow(m: Mask, r: int) -> Mask:
    """Dilate by a (2r+1) square: True wherever a True pixel lies within r pixels along both axes."""
    if r <= 0:
        return m
    return _grow_rows(_grow_rows(m, r).T, r).T


def canvas_defects(img: Frame, scale: float, exclude: Sequence[LogicalRect] = ()) -> tuple[int, int, Mask]:
    """(fill pixels, defect pixels, defect mask) of the canvas in a device pixel frame.

    Pages are the fill (closed over gaps of a few pixels, so a seam does not split a page in two); everything else is
    the canvas background. A pixel is a defect when it is inside a page but not the fill, or outside the pages but not
    the background. Page edges (border, shadow, selection frame), the scrollbars and the `exclude` rectangles (the
    pointer, a stroke, a selection rectangle; logical screen coordinates) are not under test."""
    y0, y1 = int(max(CANVAS_Y0 + 4, 104) * scale), int((CANVAS_Y1 - 14) * scale)
    x0, x1 = int(CANVAS_X0 * scale), int((SCREEN_W - 16) * scale)
    cv = img[y0:y1, x0:x1, :3].astype(np.int16)
    fill = np.abs(cv - np.array(FILL, dtype=np.int16)).max(axis=2) <= TOLERANCE
    others = cv[~fill]
    if len(others) == 0:
        return int(fill.sum()), 0, np.zeros_like(fill)
    # Most of what is not a page is the background; page borders and shadows are a thin minority
    bg = np.median(others, axis=0).astype(np.int16)
    background = np.abs(cv - bg).max(axis=2) <= TOLERANCE
    close = max(2, round(3 * scale))
    pages = ~_grow(~_grow(fill, close), close)
    edge = np.zeros_like(pages)
    edge[1:] |= pages[1:] != pages[:-1]
    edge[:, 1:] |= pages[:, 1:] != pages[:, :-1]
    bad = ((pages & ~fill) | (~pages & ~background)) & ~_grow(edge, round(18 * scale))
    for ex0, ey0, ex1, ey1 in exclude:
        bad[max(0, int(ey0 * scale) - y0):max(0, int(ey1 * scale) - y0),
            max(0, int(ex0 * scale) - x0):max(0, int(ex1 * scale) - x0)] = False
    return int(fill.sum()), int(bad.sum()), bad


def describe(bad: Mask) -> str:
    """Rows/columns (device pixels, relative to the scanned area) that hold most defects: a seam is one of them."""
    if not bad.any():
        return "none"
    # As lists of int: the types of NumPy for sums and for indexing with a sorted order change between its versions
    per_row: list[int] = bad.sum(axis=1).tolist()
    per_col: list[int] = bad.sum(axis=0).tolist()
    top_rows = sorted(((i, n) for i, n in enumerate(per_row) if n), key=lambda line: line[1], reverse=True)[:4]
    top_cols = sorted(((i, n) for i, n in enumerate(per_col) if n), key=lambda line: line[1], reverse=True)[:4]
    return f"rows (y, px) {top_rows}, cols (x, px) {top_cols}"


def pointer_box(p: tuple[float, float]) -> LogicalRect:
    return (p[0] - 8, p[1] - 8, p[0] + 40, p[1] + 48)


class SeamCheck:
    def __init__(self, t: T, scale: float) -> None:
        self.t = t
        self.scale = scale
        self.pointer: tuple[float, float] = (float(PARK[0]), float(PARK[1]))
        self.states = 0
        self.failed: list[str] = []

    def move(self, x: float, y: float) -> None:
        self.pointer = (x, y)
        self.t.move(x, y)

    def look(self, label: str, exclude: Sequence[LogicalRect] = (), img: Frame | None = None) -> None:
        img = self.t.frame() if img is None else img
        fill, bad, mask = canvas_defects(img, self.scale, [pointer_box(self.pointer), *exclude])
        self.states += 1
        if fill == 0:
            self.t.check(False, f"solid page visible ({label})", "no fill pixel in the canvas")
            return
        if bad:
            self.failed.append(f"{label}: {bad} px ({describe(mask)})")
            if len(self.failed) <= 6:
                self.t.snap(label, img)

    def report(self) -> None:
        self.t.check(not self.failed, f"no line across the canvas in {self.states} states at scale {self.scale:g}",
                     "; ".join(self.failed[:8]) or "every page pixel is the fill, every margin pixel the background")


def zoom_and_scroll(c: SeamCheck, steps: Sequence[str], scrolls: int = 3) -> None:
    """Zoom step by step; look right away (scaled preview of the old zoom), once settled, then while smooth scrolling."""
    t = c.t
    c.move(700, 400)
    for i, z in enumerate(steps):
        t.combo(f"ctrl+{z}")
        for k in range(3):
            c.look(f"zoom{i}{z}-preview{k}")
        t.settle(timeout=8)
        c.look(f"zoom{i}{z}")
        for j in range(scrolls):
            # touchpad style, so the scroll offset is fractional
            t.sess.inject(f"sc v {(5.3 + 4.1 * j) * (-1 if (i + j) % 3 == 2 else 1):.2f}")
            t.sess.inject("sync")
            time.sleep(0.12)
            c.look(f"zoom{i}{z}-scroll{j}")


def partial_repaints(c: SeamCheck) -> None:
    """A stroke being drawn and undone, a selection rectangle being dragged: repaints of part of a page."""
    t = c.t
    t.combo("ctrl+0")
    t.settle(timeout=8)
    t.tool("pen")
    stroke = [(560.0, 300.0), (640.0, 330.0), (720.0, 300.0), (800.0, 340.0)]
    stroke_box: LogicalRect = (540, 280, 820, 360)
    c.move(*stroke[0])
    time.sleep(0.05)
    t.down()
    for x, y in stroke[1:]:
        c.move(x, y)
        time.sleep(0.03)
    t.sess.inject("sync")
    time.sleep(0.15)
    c.look("stroke-in-progress", [stroke_box])  # the page has an active overlay: drawn through the canvas tiles
    t.up()
    t.settle(timeout=4)
    c.look("stroke-done", [stroke_box])
    t.combo("ctrl+z")
    t.settle(timeout=6)
    c.look("stroke-undone")

    t.select_tool("rect")
    sel_box: LogicalRect = (440, 180, 860, 520)
    c.move(460, 200)
    time.sleep(0.05)
    t.down()
    for k in range(1, 9):
        c.move(460 + 45 * k, 200 + 35 * k)
        time.sleep(0.03)
    t.sess.inject("sync")
    time.sleep(0.15)
    c.look("selection-dragging", [sel_box])
    t.up()
    t.settle(timeout=4)
    c.look("selection-released", [sel_box])
    t.key("Escape")
    c.move(650, 450)  # the pointer over the page
    t.settle(timeout=4)
    c.look("pointer-over-page")


def run_seams(t: T, scale: float, pages: int, slow: int, steps: Sequence[str], partial: bool) -> None:
    if scale != 1.0:
        t.set_output_scale(scale)
    pdf = t.work / "solid.pdf"
    solid_pdf(pdf, pages=pages, slow=slow)
    t.start(width=612, height=792, pages=pages, pdf=pdf)
    time.sleep(0.8)
    t.settle(timeout=10)
    c = SeamCheck(t, scale)
    c.look("start")
    zoom_and_scroll(c, steps)
    if partial:
        partial_repaints(c)
    c.report()


@scenario("render.no_tile_seams", "render")
def no_tile_seams(t: T) -> None:
    run_seams(t, 1.0, pages=2, slow=0, steps=["plus"] * 6, partial=False)


@scenario("render.no_tile_seams_hidpi2", "render")
def no_tile_seams_hidpi2(t: T) -> None:
    """Integer HiDPI: the zoom preview is drawn scaled (texture scale nodes went through a blurry 1x offscreen)."""
    run_seams(t, 2.0, pages=4, slow=500, steps=["plus", "plus", "minus", "minus", "minus", "plus"], partial=True)


@scenario("render.no_tile_seams_hidpi1_25", "render")
def no_tile_seams_hidpi1_25(t: T) -> None:
    """Fractional HiDPI. Under nested niri GTK draws at 1.25: the page is always drawn scaled (its buffer is at the
    widget scale factor, 2) and the canvas starts between two device pixels. Under cage GTK draws at 2."""
    run_seams(t, 1.25, pages=4, slow=0, steps=["plus", "plus", "minus", "minus"], partial=True)


def ink_shades(img: Frame, box: tuple[int, int, int, int]) -> tuple[int, int]:
    """(solid ink, half tone) pixels of black strokes on a plain page inside `box`, in device pixels.

    Measured between the darkest ink and the paper in the box, so that the tint of a selection does not count, and
    without the saturated frame and handles of a selection, which lie next to the outermost strokes."""
    x0, y0, x1, y1 = box
    crop = img[y0:y1, x0:x1].astype(float)
    lum = crop.sum(axis=2)[crop[..., 2] - crop[..., 0] < 60] / 3
    # numpy leaves a type of an overload open
    ink = float(np.percentile(lum, 0.5))  # pyright: ignore[reportUnknownMemberType]
    paper = float(np.median(lum))
    level = (lum - ink) / max(1.0, paper - ink)
    return int((level < 0.15).sum()), int(((level >= 0.15) & (level < 0.85)).sum())


def run_selection_sharpness(t: T, scale: float) -> None:
    """A selection is painted from a buffer: it must have the resolution of the screen, like the page itself."""
    t.set_output_scale(scale)
    fan: list[StrokeSpec] = [{"pts": [(150, 120), (150 + 40 * k, 300)], "color": "#000000ff", "width": 1.6}
                             for k in range(6)]
    doc = t.fixture(width=480, height=480, strokes=fan)
    t.launch(doc)
    t.select_tool("rect")
    t.park_pointer()
    before = t.settle(timeout=8, quiet=0.4)
    # the ink, searched in the canvas only (the toolbars are dark too)
    cx0, cy0 = int((CANVAS_X0 + 40) * scale), int((CANVAS_Y0 + 60) * scale)
    canvas = before[cy0 : int((CANVAS_Y1 - 20) * scale), cx0 : int((SCREEN_W - 60) * scale)]
    ys, xs = np.nonzero(canvas.astype(int).sum(axis=2) < 120)
    if not t.check(len(xs) > 100, "the strokes are visible", f"{len(xs)} dark px"):
        return
    box = (cx0 + int(xs.min()) - 2, cy0 + int(ys.min()) - 2, cx0 + int(xs.max()) + 3, cy0 + int(ys.max()) + 3)
    solid, half = ink_shades(before, box)
    t.snap("deselected", before)
    t.drag([((box[0]) / scale - 25, (box[1]) / scale - 25), (box[2] / scale + 25, box[3] / scale + 25)], step=10)
    t.park_pointer()
    selected = t.settle(timeout=6, quiet=0.4)
    t.snap("selected", selected)
    sel_solid, sel_half = ink_shades(selected, box)
    t.check(sel_solid >= 0.9 * solid and sel_half <= 1.2 * half,
            f"selected strokes are as sharp as on the page at scale {scale:g}",
            f"solid ink {solid} -> {sel_solid} px, half tones {half} -> {sel_half} px")


@scenario("render.selection_sharp_hidpi2", "render")
def selection_sharp_hidpi2(t: T) -> None:
    run_selection_sharpness(t, 2.0)


@scenario("render.selection_sharp_hidpi1_25", "render")
def selection_sharp_hidpi1_25(t: T) -> None:
    """Under nested niri GTK draws at 1.25 itself; under cage it draws at 2."""
    run_selection_sharpness(t, 1.25)
