"""Export from the command line: formats by option and extension, options, exit codes and messages."""
import gzip
import json
import shutil
import subprocess
from pathlib import Path
from typing import Any

import numpy as np

from e2elib import Frame, T, read_png, scenario, write_png, write_xopp


def run(t: T, *args: str) -> tuple[int, str]:
    """The application without a window, with throw-away XDG directories. Returns the exit code and its output."""
    env = dict(t.sess.base_env, HOME=str(t.work), XDG_CONFIG_HOME=str(t.work / "xdg"),
               XDG_DATA_HOME=str(t.work / "xdg"), XDG_CACHE_HOME=str(t.work / "xdg"))
    done = subprocess.run([str(t.sess.build_dir / "xournalpp"), *args], env=env, cwd=str(t.work),
                          capture_output=True, text=True, timeout=60)
    return done.returncode, done.stdout + done.stderr


def written(t: T, prefix: str) -> list[str]:
    return sorted(p.name for p in t.work.glob(prefix + "*"))


def png_size(path: Path) -> tuple[int, int]:
    head = path.read_bytes()[:24]
    return int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")


@scenario("export.command_line", "export")
def command_line(t: T) -> None:
    write_xopp(t.work / "doc.xopp", pages=3, width=200, height=260)

    code, out = run(t, "doc.xopp", "-i", "a.png")
    t.check(code == 0 and "Image file successfully created" in out, "PNG export succeeds", out)
    t.check(written(t, "a") == ["a-1.png", "a-2.png", "a-3.png"], "one file per page", str(written(t, "a")))
    t.check(png_size(t.work / "a-1.png") == (833, 1083), "300 dpi", str(png_size(t.work / "a-1.png")))

    run(t, "doc.xopp", "-i", "w.png", "--export-png-width=100", "--export-range=2")
    t.check(written(t, "w") == ["w.png"] and png_size(t.work / "w.png") == (100, 130), "width and a single page",
            str(written(t, "w")))

    run(t, "doc.xopp", "-i", "s.svg", "--export-range=2-")
    t.check(written(t, "s") == ["s-2.svg", "s-3.svg"], "SVG by the extension", str(written(t, "s")))

    code, out = run(t, "doc.xopp", "-i", "j.xoj", "--export-range=1")
    t.check(code == 1 and "has to end in .png or .svg" in out and written(t, "j") == [],
            "any other extension is refused", f"{code} {out}")

    code, out = run(t, "doc.xopp", "-p", "p.png", "--export-range=1-2", "--export-no-background")
    t.check(code == 0 and "PDF file successfully created" in out, "PDF export succeeds", out)
    t.check((t.work / "p.png").read_bytes()[:4] == b"%PDF", "-p writes a PDF whatever the name says")

    code, out = run(t, "doc.xopp", "-i", "e.png", "--export-range=9")
    t.check(code == 253 and "Error exporting image: ElementRange::parse(): given element index is larger than "
            "maximum count." in out, "a bad image range", f"{code} {out}")
    code, out = run(t, "doc.xopp", "-p", "no/such/e.pdf")
    t.check(code == 253 and "Error exporting PDF: " in out, "an unwritable PDF", f"{code} {out}")
    code, out = run(t, "missing.xopp", "-p", "e.pdf")
    t.check(code == 254 and "Error loading document: " in out, "a missing input", f"{code} {out}")
    t.check(written(t, "e") == [], "nothing is written on errors", str(written(t, "e")))

    shutil.copy(t.work / "p.png", t.work / "bg.pdf")
    linked = t.work / "linked.xopp"
    write_xopp(linked, pages=2, width=200, height=260, pdf=t.work / "bg.pdf")
    before = (t.work / "bg.pdf").read_bytes()
    code, out = run(t, "linked.xopp", "-p", "bg.pdf")
    t.check(code == 253 and "Do not overwrite the background PDF! This will cause errors!" in out,
            "the background PDF is not overwritten", f"{code} {out}")
    t.check((t.work / "bg.pdf").read_bytes() == before, "it is unchanged")


def outlined_pdf(path: Path) -> None:
    """Three empty pages with the bookmarks "First chapter" (page 1) > "Detail" (page 2), and "Second chapter" (page 2)
    > "Summary" (page 3)."""
    page = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 260] >>"
    objects = ["<< /Type /Catalog /Pages 2 0 R /Outlines 6 0 R >>",
               "<< /Type /Pages /Kids [3 0 R 4 0 R 5 0 R] /Count 3 >>", page, page, page,
               "<< /Type /Outlines /First 7 0 R /Last 9 0 R /Count 4 >>",
               "<< /Title (First chapter) /Parent 6 0 R /Next 9 0 R /First 8 0 R /Last 8 0 R /Count 1 "
               "/Dest [3 0 R /Fit] >>",
               "<< /Title (Detail) /Parent 7 0 R /Dest [4 0 R /Fit] >>",
               "<< /Title (Second chapter) /Parent 6 0 R /Prev 7 0 R /First 10 0 R /Last 10 0 R /Count 1 "
               "/Dest [4 0 R /Fit] >>",
               "<< /Title (Summary) /Parent 9 0 R /Dest [5 0 R /Fit] >>"]
    pdf = b"%PDF-1.7\n"
    offsets: list[int] = []
    for i, body in enumerate(objects):
        offsets.append(len(pdf))
        pdf += f"{i + 1} 0 obj\n{body}\nendobj\n".encode()
    xref = len(pdf)
    pdf += f"xref\n0 {len(objects) + 1}\n0000000000 65535 f \n".encode()
    pdf += "".join(f"{o:010d} 00000 n \n" for o in offsets).encode()
    pdf += f"trailer\n<< /Size {len(objects) + 1} /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n".encode()
    path.write_bytes(pdf)


def outline(path: Path) -> str:
    """"Title@page[children] ..." as qpdf reads it."""
    done = subprocess.run(["qpdf", "--json=2", "--json-key=outlines", str(path)], capture_output=True, text=True,
                          check=True, timeout=30)

    def text(items: list[dict[str, Any]]) -> str:
        return " ".join(f"{i['title']}@{i['destpageposfrom1']}" + (f"[{text(i['kids'])}]" if i["kids"] else "")
                        for i in items)

    return text(json.loads(done.stdout)["outlines"])


@scenario("export.bookmarks", "export")
def bookmarks(t: T) -> None:
    """The notebook has lost the first page of its PDF. Both exporters keep the other bookmarks, those below a lost one
    one level up, and they lead to the pages of the exported file."""
    outlined_pdf(t.work / "book.pdf")
    xml = ('<?xml version="1.0"?><xournal creator="xopp-e2e" fileversion="4">'
           f'<page width="200" height="260"><background type="pdf" domain="absolute" filename="{t.work / "book.pdf"}" '
           'pageno="2"/><layer/></page>'
           '<page width="200" height="260"><background type="pdf" pageno="3"/><layer/></page></xournal>')
    with gzip.open(t.work / "doc.xopp", "wb") as f:
        f.write(xml.encode())

    want = "Detail@1 Second chapter@1[Summary@2]"
    for backend in ("cairo", "qpdf"):
        for name, extra, expected in (("all", [], want),
                                      ("part", ["--export-range=2"], "Summary@1"),
                                      ("layers", ["--export-layers-progressively"], want)):
            out = f"{backend}-{name}.pdf"
            code, log = run(t, "doc.xopp", "-p", out, f"--export-pdf-backend={backend}", *extra)
            if not t.check(code == 0 and (t.work / out).exists(), f"{out} is written", log):
                continue
            got = outline(t.work / out)
            t.check(got == expected, f"{out}: bookmarks", got)
            checked = subprocess.run(["qpdf", "--check", str(t.work / out)], capture_output=True, text=True, timeout=30)
            t.check(checked.returncode == 0, f"{out}: qpdf finds nothing wrong", checked.stdout + checked.stderr)


@scenario("export.work_meanwhile", "export")
def work_meanwhile(t: T) -> None:
    """The user draws, undoes, adds a page and saves while a slow export runs. The file is as the notebook was when it
    was asked for."""
    count = 700  # About 50 seconds, twice as long as what the user does meanwhile
    picture: Frame = np.zeros((1500, 2500, 3), dtype=np.uint8)
    rows, columns = np.indices((1500, 2500))
    picture[..., 0], picture[..., 1], picture[..., 2] = (  # Takes its time to compress
        235 + (columns + rows) % 21, 235 + columns * 7 % 21, 235 + rows * 11 % 21)
    write_png(t.work / "paper.png", picture)
    paper = f'<background type="pixmap" domain="absolute" filename="{t.work / "paper.png"}"/>'
    white = '<background type="solid" color="#ffffffff" style="plain"/>'
    same = '<background type="pixmap" domain="clone" filename="1"/>'
    with gzip.open(t.work / "doc.xopp", "wb") as f:
        f.write(('<?xml version="1.0"?><xournal creator="xopp-e2e" fileversion="4">' +
                 "".join(f'<page width="800" height="480">{first}<layer/></page>' for first in (white, paper)) +
                 f'<page width="800" height="480">{same}<layer/></page>' * (count - 2) + "</xournal>").encode())
    t.page_w = 800
    t.launch(t.work / "doc.xopp")
    t.park_pointer()
    t.settle()
    t.find_page()
    out = t.work / "slow.pdf"
    t.command("export as pdf", settle=False)
    t.choose_file(out)
    t.check(not out.exists(), "the export runs")

    t.tool("pen")
    t.draw([(100, 100), (300, 120)])
    t.draw([(100, 200), (300, 220)])
    t.combo("ctrl+z")
    t.draw([(100, 300), (300, 320)])
    t.snap("drawn-during-the-export")
    t.combo("ctrl+d")
    t.save()
    t.snap("saved-during-the-export")
    still_running = not out.exists()
    doc = t.doc()
    t.check(still_running, "the export outlasts all of that")
    t.check(len(doc.strokes) == 2 and sorted(round(s.bbox[1], -2) for s in doc.strokes) == [100, 300],
            "two lines are saved, without the one which was undone", str([s.bbox for s in doc.strokes]))
    t.check(len(doc.pages) == count + 1, "and the new page", str(len(doc.pages)))

    t.check(t.wait_for(out.exists, 400, what="exported file"), "the export ends")
    subprocess.run(["pdftoppm", "-r", "72", "-f", "1", "-l", "1", "-png", "-singlefile", str(out), str(t.work / "first")],
                   check=True, timeout=60)
    dark = int((read_png(t.work / "first.png").astype(int).sum(axis=2) < 300).sum())
    t.check(dark == 0, "the exported page has no line", str(dark))
    pages = subprocess.run(["qpdf", "--show-npages", str(out)], capture_output=True, text=True, timeout=60)
    t.check(pages.stdout.strip() == str(count), "nor a new page", pages.stdout + pages.stderr)

    t.draw([(100, 400), (300, 410)])
    t.save()
    t.check(len(t.doc().strokes) == 3, "the work goes on after it", str(len(t.doc().strokes)))
