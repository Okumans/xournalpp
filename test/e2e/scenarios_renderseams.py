"""A page must never show a grid of faint lines where its render tiles meet.

The page buffer is uploaded as 512 device pixel texture tiles. Drawn at fractional widget positions (non integer zoom,
fractional scroll offset) the shared edge of two tiles was antialiased and the background shone through as a faint
line. A PDF whose page is one solid fill makes every such line a pixel that differs from the fill.
"""
import time
from pathlib import Path

from e2elib import CANVAS_X0, CANVAS_Y0, CANVAS_Y1, Frame, T, scenario

FILL = (90, 140, 190)
TOLERANCE = 2


def solid_pdf(path: Path) -> None:
    """One 612x792 page covered by a single solid fill."""
    stream = b"%.3f %.3f %.3f rg 0 0 612 792 re f" % tuple(c / 255 for c in FILL)
    objs = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R >>",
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


def seam_pixels(img: Frame) -> tuple[int, int]:
    """(fill pixels, pixels inside the filled area that deviate from the fill) in the canvas."""
    cv = img[CANVAS_Y0:CANVAS_Y1, CANVAS_X0:, :3].astype(int)
    dev = abs(cv - FILL).max(axis=2)
    fill = dev <= TOLERANCE
    if fill.sum() < 5000:
        return 0, 0
    cols, rows = fill.sum(axis=0), fill.sum(axis=1)
    xs = (cols >= 0.5 * cols.max()).nonzero()[0]
    ys = (rows >= 0.5 * rows.max()).nonzero()[0]
    # The page edge (border, shadow, clipped window) is not under test: look at the interior only
    inner = dev[ys.min() + 4:ys.max() - 3, xs.min() + 4:xs.max() - 3]
    return int(fill.sum()), int((inner > TOLERANCE).sum())


@scenario("render.no_tile_seams", "render")
def no_tile_seams(t: T) -> None:
    pdf = t.work / "solid.pdf"
    solid_pdf(pdf)
    t.start(width=612, height=792, pages=1, pdf=pdf)
    time.sleep(0.8)
    t.settle(timeout=8)
    for step in range(7):
        if step:
            t.combo("ctrl+plus")
            t.settle(timeout=6)
        for scroll in range(3):
            if scroll:
                t.scroll(dy=1)
                t.settle(timeout=4)
            img = t.frame()
            fill, bad = seam_pixels(img)
            label = f"zoom-step{step}-scroll{scroll}"
            if bad or (step, scroll) == (4, 0):
                t.snap(label, img)
            t.check(fill > 0, f"solid page visible ({label})", f"{fill} fill pixels")
            t.check(bad == 0, f"no seam pixels at {label}", f"{bad} pixels deviate from the fill")
