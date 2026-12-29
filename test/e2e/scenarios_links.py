"""Links on elements: setting them for a selection, following them, their look, and the exported PDF."""
import base64
import gzip
import re
import shutil
import subprocess
import time
from pathlib import Path

import numpy as np

from e2elib import AppSettings, Frame, T, frame_diff, make_pdf, region, scenario, write_png, xopp_xml
from scenarios_canvas_accent import app_settings
from scenarios_export import run
from scenarios_pdflinks import ctrl_click, register_uri_handler
from scenarios_shape_style import STROKE_SELECTED, select_object, separators

PAGE_W, PAGE_H = 800, 480
PAGE_AT = (240, 59, 240 + PAGE_W - 1, 59 + PAGE_H - 1)     # the first page on screen after the start
WEB = "https://example.org/a?b=1&c='d'"

# One of each kind of element. Where to click, in page coordinates
ON_STROKE = (140, 50)
ON_SHAPE = (370, 150)          # its lower edge
ON_IMAGE = (600, 90)
ON_TEXT = (90, 248)
ON_FORMULA = (350, 250)
ON_LINK = (600, 249)


def small_pdf(t: T) -> bytes:
    """A picture of a formula: a small page with a word"""
    path = t.work / "formula.pdf"
    make_pdf(path, pages=1, texts=["xyz"])
    raw = path.read_bytes().replace(b"[0 0 612 792]", b"[0 0 140 050]").replace(b"72 700 Td", b"30 010 Td")
    return raw.replace(b"72 500 200 120 re", b"72 500 200 001 re")


def attr(url: str) -> str:
    return ' url="' + url.replace("&", "&amp;").replace('"', "&quot;").replace("<", "&lt;") + '"' if url else ""


def document(t: T, urls: dict[str, str], bg: str = "#ffffffff", ink: str = "#202020ff", pages: int = 3) -> Path:
    """Three pages. The first has an element of each kind; `urls` says which are linked. Page 3 has a red line."""
    png = t.work / "picture.png"
    yy, xx = np.mgrid[0:60, 0:90]
    channels = [xx * 2 + 40, yy * 3 + 40, np.full_like(xx, 150)]
    # numpy leaves a type of an overload open
    img = np.stack(channels, axis=2).astype(np.uint8)  # pyright: ignore[reportUnknownMemberType]
    write_png(png, img)
    wave = " ".join(f"{60 + i * 4} {60 + 14 * np.sin(i / 5):.2f}" for i in range(41))

    def url(kind: str) -> str:
        return attr(urls.get(kind, ""))

    page1 = (
        f'<stroke tool="pen" color="{ink}" width="3" capStyle="round"{url("stroke")}>{wave}</stroke>\n'
        f'<shape id="1111111111111111" kind="rectangle" color="{ink}" width="2" x="370" y="100" w="140" h="100"'
        f' angle="0" corners="round"{url("shape")}/>\n'
        f'<image left="550" top="40" right="700" bottom="140"{url("image")}>'
        f'{base64.b64encode(png.read_bytes()).decode()}</image>\n'
        f'<text font="Sans" size="16" x="60" y="230" color="{ink}"{url("text")}>A text box\nwith two lines</text>\n'
        f'<teximage text="xyz" left="300" top="230" right="440" bottom="280"{url("formula")}>'
        f'{base64.b64encode(small_pdf(t)).decode()}</teximage>\n')
    if "link" in urls:
        page1 += (f'<link align="left" font="Sans" size="16" matrix="1 0 0 1 560 236" color="{ink}"{url("link")}>'
                  'A link element</link>\n')
    out = ["<?xml version='1.0' standalone='no'?>", '<xournal creator="xopp-e2e" fileversion="7">']
    for n in range(pages):
        out.append(f'<page width="{PAGE_W}" height="{PAGE_H}"><background type="solid" color="{bg}" style="plain"/>'
                   '<layer>')
        if n == 0:
            out.append(page1)
        if n == 2:
            out.append('<stroke tool="pen" color="#e63333ff" width="20">100 200 700 200</stroke>')
        out.append("</layer></page>")
    out.append("</xournal>")
    path = t.work / "doc.xopp"
    path.write_bytes(gzip.compress("\n".join(out).encode()))
    return path


def start(t: T, urls: dict[str, str], settings: AppSettings | None = None) -> Frame:
    t.page_w = PAGE_W
    t.launch(document(t, urls), settings=settings)
    t.park_pointer()
    t.settle()
    t.find_page()
    return t.settle(timeout=3, quiet=0.4)


def urls_in(path: Path) -> list[str]:
    """The addresses in a notebook, in order (page 1 only has elements that can be linked here)"""
    return [u.replace("&amp;", "&").replace("&apos;", "'").replace("&#39;", "'").replace("&lt;", "<")
            for u in re.findall(r'\burl="([^"]*)"', xopp_xml(path).decode())]


def red_line(img: Frame) -> int:
    """How much of the red line of page 3 is on screen"""
    px = img[95:, 60:1200].astype(int)
    return int((np.abs(px - np.array((230, 51, 51))).sum(axis=2) < 20).sum())


def pdf_links(path: Path) -> list[list[str]]:
    """For each page of a PDF where its links lead: the address, or "page 2"."""
    def qpdf(*args: str) -> str:
        done = subprocess.run(["qpdf", *args], capture_output=True, timeout=30)
        return done.stdout.decode("latin-1")

    text = qpdf("--qdf", "--no-original-object-ids", "--object-streams=disable", str(path), "-")
    shown = path.with_suffix(".qdf.pdf")
    shown.write_bytes(text.encode("latin-1"))
    numbers = {m[1]: int(m[0])
               for m in re.findall(r"^page (\d+): (\d+) \d+ R", qpdf("--show-pages", str(shown)), re.M)}
    objects = {m[0]: m[1] for m in re.findall(r"^(\d+) 0 obj\n(.*?)^endobj", text, re.M | re.S)}
    names = dict(re.findall(r"\((.*?)\)\s+(\d+) 0 R", "".join(o for o in objects.values() if "/Names" in o)))
    links: list[list[str]] = [[] for _ in numbers]
    for obj, number in numbers.items():
        annots = re.search(r"/Annots (\[.*?\]|\d+ 0 R)", objects[obj], re.S)
        if not annots:
            continue
        array = annots[1] if annots[1].startswith("[") else objects[annots[1].split()[0]]
        for ref in re.findall(r"(\d+) 0 R", array):
            body = objects[ref]
            uri = re.search(r"/URI \((.*)\)$", body, re.M)
            dest = re.search(r"/Dest\s*\[\s*(\d+) 0 R", body)
            named = re.search(r"/Dest\s*\((.*?)\)", body)
            if uri:
                links[number - 1].append(re.sub(r"\\(.)", r"\1", uri[1]))
            elif dest:
                links[number - 1].append(f"page {numbers[dest[1]]}")
            elif named and named[1] in names:
                found = re.search(r"(\d+) 0 R", objects[names[named[1]]])
                links[number - 1].append(f"page {numbers[found[1]]}" if found else "?")
            else:
                links[number - 1].append("? " + body)
    return links


@scenario("links.set_with_the_popover", "links")
def set_with_the_popover(t: T) -> None:
    """Select a stroke, Ctrl+Shift+K, type an address, Enter. One Ctrl+Z takes it back; the page choice works too."""
    start(t, {})
    plain = xopp_xml(t.doc_path)
    t.check(b"url" not in plain, "no link in the fixture")
    select_object(t, *ON_STROKE)
    before = t.settle(timeout=2, quiet=0.3)
    seps = separators(before)
    t.check(len(seps) == len(STROKE_SELECTED) - 1, "the style bar has a Link group", str(seps))
    t.combo("ctrl+shift+k")
    opened = t.wait_for(lambda: frame_diff(before, t.frame()) > 3000, 5)
    t.settle(timeout=2, quiet=0.3)
    t.snap("popover")
    t.check(opened, "Ctrl+Shift+K opens the popover")
    t.type("example.org/path")
    t.settle(timeout=2, quiet=0.3)
    t.snap("popover-typed")
    t.key("Return")
    t.settle(timeout=2, quiet=0.3)
    t.snap("linked")
    t.check(t.save(), "save")
    t.check(urls_in(t.doc_path) == ["https://example.org/path"], "the address is completed and saved",
            str(urls_in(t.doc_path)))
    t.combo("ctrl+z")
    t.check(t.save(), "save after undo")
    t.check(urls_in(t.doc_path) == [], "one undo step removes the link", str(urls_in(t.doc_path)))


@scenario("links.style_bar_button", "links")
def style_bar_button(t: T) -> None:
    """The button of the style bar opens the popover, for a web address and for a page."""
    start(t, {"stroke": WEB})
    select_object(t, *ON_STROKE)
    t.park_pointer()
    before = t.settle(timeout=2, quiet=0.3)
    seps = separators(before)
    if len(seps) != len(STROKE_SELECTED) - 1:
        t.check(False, "the style bar has a Link group", str(seps))
        return
    t.snap("bar")
    i = STROKE_SELECTED.index("link")
    t.click((seps[i - 1] + seps[i]) // 2, 73)
    opened = t.wait_for(lambda: frame_diff(before, t.frame()) > 3000, 5)
    t.settle(timeout=2, quiet=0.3)
    t.snap("popover")
    t.check(opened, "the button opens the popover")
    # From the address back to the two choices, and to the second of them
    t.key("Tab", ["shift"])
    t.key("Right")
    t.key("space")
    t.settle(timeout=2, quiet=0.3)
    t.snap("popover-page")
    t.key("a", ["ctrl"])
    t.type("3")
    t.key("Return")
    t.settle(timeout=2, quiet=0.3)
    t.check(t.save(), "save")
    t.check(urls_in(t.doc_path) == ["#page=3"], "the link leads to page 3", str(urls_in(t.doc_path)))


@scenario("links.follow", "links")
def follow(t: T) -> None:
    """A click with the Hand tool jumps and Alt+Left returns; the pen needs Ctrl; Smart Select selects."""
    start(t, {"shape": "#page=3", "image": "#page=3"})
    t.check(red_line(t.frame()) == 0, "page 3 is not on screen")

    def jumped(what: str, expected: bool) -> None:
        t.park_pointer()
        img = t.settle(timeout=3, quiet=0.4)
        t.snap(what, img)
        t.check((red_line(img) > 1000) == expected, f"{what}: {'jumps' if expected else 'stays'}", str(red_line(img)))
        if red_line(img):
            t.key("Left", ["alt"])
            t.settle(timeout=3, quiet=0.4)
            t.check(red_line(t.frame()) == 0, f"{what}: Alt+Left goes back")

    t.key("g")
    t.click(*t.pt(*ON_IMAGE))
    jumped("hand on the image", True)
    t.key("p")
    ctrl_click(t, *t.pt(*ON_SHAPE))
    jumped("pen with Ctrl", True)
    t.click(*t.pt(600, 400))
    t.key("v")
    t.click(*t.pt(*ON_IMAGE))
    jumped("smart select", False)
    ctrl_click(t, *t.pt(*ON_IMAGE))
    jumped("smart select with Ctrl", True)


@scenario("links.unknown_scheme_asks", "links")
def unknown_scheme_asks(t: T) -> None:
    """An address that is not of the web or mail is opened only after a question."""
    out = register_uri_handler(t)
    start(t, {"image": "xoppe2e://hit/one"})
    t.key("g")
    t.park_pointer()
    before = t.settle(timeout=2, quiet=0.3)
    t.click(*t.pt(*ON_IMAGE))
    shown = t.wait_for(lambda: frame_diff(before, t.frame()) > 8000, 6, 0.15)
    t.settle(timeout=2, quiet=0.3)
    t.snap("question")
    t.check(shown, "it asks")
    t.check(not out.exists(), "nothing is opened before the answer")
    t.key("Escape")
    time.sleep(1)
    t.check(not out.exists(), "nor after Escape")


def look(t: T, name: str, settings: AppSettings, scale: float, bg: str, ink: str) -> None:
    """Pictures of every kind of element at rest and under the pointer."""
    kinds = {"stroke": ON_STROKE, "shape": ON_SHAPE, "image": ON_IMAGE, "text": ON_TEXT, "formula": ON_FORMULA,
             "link": ON_LINK}
    if scale != 1:
        t.set_output_scale(scale)
    t.page_w = PAGE_W
    t.launch(document(t, dict.fromkeys(kinds, WEB), bg=bg, ink=ink), settings=settings)
    t.park_pointer()
    t.settle(timeout=4, quiet=0.5)
    t.page_rect = PAGE_AT                       # in logical pixels, also in a picture at twice the size
    t.key("g")
    t.park_pointer()
    rest = t.settle(timeout=3, quiet=0.5)
    t.snap(f"{name}-rest", rest)
    for kind, at in kinds.items():
        x, y = t.pt(*at)
        t.move(x, y)
        time.sleep(0.1)
        t.move(x + 1, y)
        hover = t.settle(timeout=2, quiet=0.3)
        t.snap(f"{name}-hover-{kind}", hover)
        # Left of the pointer and away from its picture
        box = [int(v * scale) for v in (x - 60, y - 40, x - 12, y + 40)]
        t.check(frame_diff(region(rest, *box), region(hover, *box), 12) > 15, f"{kind} reacts to the pointer")


@scenario("links.look_light", "links")
def look_light(t: T) -> None:
    look(t, "light", app_settings(themePresetName="light", themeVariant="forceLight"), 1, "#ffffffff", "#202020ff")


@scenario("links.look_dark", "links")
def look_dark(t: T) -> None:
    look(t, "dark", app_settings(themePresetName="dark", themeVariant="forceDark"), 1, "#1e1e22ff", "#e8e8e8ff")


@scenario("links.look_light_hidpi2", "links")
def look_light_hidpi2(t: T) -> None:
    look(t, "light2", app_settings(themePresetName="light", themeVariant="forceLight"), 2, "#ffffffff", "#202020ff")


@scenario("links.look_dark_hidpi2", "links")
def look_dark_hidpi2(t: T) -> None:
    look(t, "dark2", app_settings(themePresetName="dark", themeVariant="forceDark"), 2, "#1e1e22ff", "#e8e8e8ff")


@scenario("links.file_and_export", "links")
def file_and_export(t: T) -> None:
    """Links in the exported PDF: all pages, some pages, over a PDF, and with cairo; nothing in the pictures."""
    every = {"stroke": WEB, "shape": "#page=3", "image": "https://example.org/ü ö", "text": "#page=2",
             "formula": "mailto:me@example.org", "link": "#page=3"}
    document(t, every)
    code, out = run(t, "doc.xopp", "-p", "all.pdf")
    t.check(code == 0, "export", out)
    if not shutil.which("qpdf"):
        t.note("no qpdf: the links in the PDF are not read (the unit tests do)")
        return
    found = pdf_links(t.work / "all.pdf")
    t.check(sorted(found[0]) == sorted(["https://example.org/a?b=1&c='d'", "https://example.org/%C3%BC%20%C3%B6",
                                        "mailto:me@example.org", "page 2", "page 3", "page 3"]),
            "every element is clickable in the PDF", str(found))
    t.check(found[1:] == [[], []], "and nothing else", str(found))

    run(t, "doc.xopp", "-p", "some.pdf", "--export-range=1,3")
    found = pdf_links(t.work / "some.pdf")
    t.check(sorted(f for f in found[0] if f.startswith("page")) == ["page 2", "page 2"],
            "pages count as exported, and the jump to page 2 is dropped", str(found))

    linked = t.work / "all.png"
    run(t, "doc.xopp", "-i", str(linked), "--export-range=1", "--export-png-dpi=96")
    document(t, dict.fromkeys(["link"], WEB))
    plain = t.work / "none.png"
    run(t, "doc.xopp", "-i", str(plain), "--export-range=1", "--export-png-dpi=96")
    t.check(linked.read_bytes() == plain.read_bytes(), "a linked element looks like any other in a picture")


# --- links on some words of a text -----------------------------------------------------------------------------------
WORDS = "see here or there"
WORDS_AT = (60, 60)
WORDS_SIZE = 30
PINK_TO_LINK = (-4, -36)     # in the bar over selected PDF text


def linked(text: str, *words: tuple[str, str]) -> str:
    """The `styles` attribute that links these words of the text"""
    records: list[str] = []
    for word, url in words:
        start = text.encode().index(word.encode())
        encoded = base64.b64encode(url.encode()).decode()
        records.append(f"l{start}-{start + len(word.encode())}:{encoded}")
    return f' styles="{";".join(records)}"'


def word_links(path: Path) -> list[tuple[str, str]]:
    """The linked words of the first text in a notebook, with their addresses"""
    found = re.search(r'<text\b([^>]*)>([^<]*)</text>', xopp_xml(path).decode())
    if not found:
        return []
    text = found[2].encode()
    return [(text[int(a):int(b)].decode(), base64.b64decode(url).decode())
            for a, b, url in re.findall(r"\bl(\d+)-(\d+):([A-Za-z0-9+/=]*)", found[1])]


def words_document(t: T, first_page: str, bg: str = "#ffffffff") -> Path:
    """Three pages: `first_page` on the first, a red line on the third"""
    out = ["<?xml version='1.0' standalone='no'?>", '<xournal creator="xopp-e2e" fileversion="7">']
    for body in (first_page, "", '<stroke tool="pen" color="#e63333ff" width="20">100 200 700 200</stroke>'):
        out.append(f'<page width="{PAGE_W}" height="{PAGE_H}"><background type="solid" color="{bg}" style="plain"/>'
                   f'<layer>{body}</layer></page>')
    out.append("</xournal>")
    path = t.work / "doc.xopp"
    path.write_bytes(gzip.compress("\n".join(out).encode()))
    return path


def one_text(styles: str = "", ink: str = "#202020ff") -> str:
    return (f'<text font="Sans" size="{WORDS_SIZE}" x="{WORDS_AT[0]}" y="{WORDS_AT[1]}" color="{ink}"{styles}>'
            f'{WORDS}</text>')


def start_words(t: T, styles: str = "") -> Frame:
    t.page_w = PAGE_W
    t.launch(words_document(t, one_text(styles)))
    t.park_pointer()
    t.settle()
    t.find_page()
    return t.settle(timeout=3, quiet=0.4)


ON_SEE = (85, 82)
ON_HERE = (155, 82)


def edit_here(t: T) -> None:
    """Opens the text and selects the word "here" with a double-click"""
    t.key("i")
    t.click(*t.pt(*ON_SEE))
    t.settle(timeout=2, quiet=0.3)
    t.click(*t.pt(*ON_HERE), count=2)
    t.settle(timeout=2, quiet=0.3)


def open_popover(t: T) -> None:
    before = t.settle(timeout=2, quiet=0.3)
    t.combo("ctrl+shift+k")
    t.check(t.wait_for(lambda: frame_diff(before, t.frame()) > 3000, 5), "Ctrl+Shift+K opens the popover")
    t.settle(timeout=2, quiet=0.3)


@scenario("links.words_set_change_remove", "links")
def words_set_change_remove(t: T) -> None:
    """Link a selected word, type on, change the link with only the cursor in it, remove it, undo."""
    start_words(t)
    edit_here(t)
    open_popover(t)
    t.snap("popover")
    t.type("example.org")
    t.key("Return")
    t.settle(timeout=2, quiet=0.3)
    t.snap("linked")
    # The word is still selected and the keys are for the text: B makes it bold
    t.combo("ctrl+b")
    t.settle()
    t.check(t.save(), "save")
    t.check(word_links(t.doc_path) == [("here", "https://example.org")], "the word is a link", str(word_links(t.doc_path)))
    t.check(t.doc().texts[0].text == WORDS, "the text is as before", t.doc().texts[0].text)

    edit_here(t)
    t.key("Left")
    t.key("Right")
    open_popover(t)
    t.key("a", ["ctrl"])
    t.type("example.org/two")
    t.key("Return")
    t.settle(timeout=2, quiet=0.3)
    t.key("End")
    t.type(" now")
    t.settle(timeout=2, quiet=0.3)
    t.check(t.save(), "save")
    t.check(word_links(t.doc_path) == [("here", "https://example.org/two")],
            "the cursor is enough to change the whole link", str(word_links(t.doc_path)))
    t.check(t.doc().texts[0].text == WORDS + " now", "typing goes on in the text", t.doc().texts[0].text)

    edit_here(t)
    open_popover(t)
    # From the address over the buttons back to "Remove Link", which comes first of them
    t.key("Tab")
    t.key("Return")
    t.settle(timeout=2, quiet=0.3)
    t.snap("removed")
    t.check(t.save(), "save")
    t.check(word_links(t.doc_path) == [], "the link is removed", str(word_links(t.doc_path)))
    t.combo("ctrl+z")
    t.settle()
    t.check(t.save(), "save after undo")
    t.check(word_links(t.doc_path) == [("here", "https://example.org/two")], "undo brings it back",
            str(word_links(t.doc_path)))


@scenario("links.words_follow", "links")
def words_follow(t: T) -> None:
    """Only the linked word reacts: with the Hand tool, with Ctrl, and with Ctrl while the text is edited."""
    start_words(t, linked(WORDS, ("here", "#page=3")))
    t.check(red_line(t.frame()) == 0, "page 3 is not on screen")

    def jumped(what: str, expected: bool) -> None:
        t.park_pointer()
        img = t.settle(timeout=3, quiet=0.4)
        t.snap(what.replace(" ", "-"), img)
        t.check((red_line(img) > 1000) == expected, f"{what}: {'jumps' if expected else 'stays'}", str(red_line(img)))
        if red_line(img):
            t.key("Left", ["alt"])
            t.settle(timeout=3, quiet=0.4)
            t.check(red_line(t.frame()) == 0, f"{what}: Alt+Left goes back")

    t.key("g")
    t.click(*t.pt(*ON_SEE))
    jumped("hand beside the word", False)
    t.click(*t.pt(*ON_HERE))
    jumped("hand on the word", True)
    t.key("p")
    ctrl_click(t, *t.pt(*ON_HERE))
    jumped("pen with Ctrl", True)
    t.key("i")
    t.click(*t.pt(*ON_SEE))
    t.settle(timeout=2, quiet=0.3)
    t.click(*t.pt(*ON_HERE))
    jumped("click while editing", False)
    ctrl_click(t, *t.pt(*ON_HERE))
    img = t.settle(timeout=3, quiet=0.4)
    t.snap("editing-with-Ctrl", img)
    t.check(red_line(img) > 1000, "Ctrl+click while editing follows the word", str(red_line(img)))


def words_look(t: T, name: str, settings: AppSettings, scale: float, bg: str, ink: str) -> None:
    """Pictures of linked words: plain, wrapped, of several sizes, from right to left, slanted, in a label."""
    wrapped = "one two three four five six seven eight nine ten"
    hebrew = "abc \u05d0\u05d1\u05d2 \u05d3\u05d4\u05d5 def"
    sizes = "small LARGE small"
    big = base64.b64encode(b"Sans").decode()
    address = base64.b64encode(WEB.encode()).decode()
    body = (
        one_text(linked(WORDS, ("here", WEB), ("there", "#page=2")), ink)
        + f'<text font="Sans" size="18" x="60" y="130" wrap="160" color="{ink}"'
          f'{linked(wrapped, ("three four five six seven", WEB))}>{wrapped}</text>'
        + f'<text font="Sans" size="14" x="60" y="260" color="{ink}"'
          f' styles="6-11:{big}:36;l0-11:{address}">{sizes}</text>'
        + f'<text font="Sans" size="22" x="60" y="340" color="{ink}"'
          f'{linked(hebrew, (hebrew[4:7], WEB))}>{hebrew}</text>'
        + f'<text font="Sans" size="20" matrix="0.94 0.342 -0.342 0.94 420 60" color="{ink}"'
          f'{linked(WORDS, ("here", WEB))}>{WORDS}</text>'
        + f'<shape id="1111111111111111" kind="rectangle" color="{ink}" width="2" x="420" y="260" w="240" h="100"'
          f' angle="0" corners="round"><label font="Sans" size="20" color="{ink}"'
          f'{linked("a label here", ("here", WEB))}>a label here</label></shape>')
    if scale != 1:
        t.set_output_scale(scale)
    t.page_w = PAGE_W
    t.launch(words_document(t, body, bg), settings=settings)
    t.park_pointer()
    t.settle(timeout=4, quiet=0.5)
    t.page_rect = PAGE_AT
    t.key("g")
    t.park_pointer()
    rest = t.settle(timeout=3, quiet=0.5)
    t.snap(f"{name}-rest", rest)
    x, y = t.pt(*ON_HERE)
    t.move(x, y)
    time.sleep(0.1)
    t.move(x + 1, y)
    hover = t.settle(timeout=2, quiet=0.3)
    t.snap(f"{name}-hover", hover)
    box = [int(v * scale) for v in (x - 30, y - 20, x - 5, y + 25)]
    t.check(frame_diff(region(rest, *box), region(hover, *box), 12) > 15, "the word reacts to the pointer")
    t.key("i")
    t.click(*t.pt(*ON_SEE))
    t.settle(timeout=2, quiet=0.3)
    t.click(*t.pt(*ON_HERE), count=2)
    t.park_pointer()
    t.settle(timeout=2, quiet=0.3)
    t.snap(f"{name}-editing")
    open_popover(t)
    t.snap(f"{name}-popover")


@scenario("links.words_look_light", "links")
def words_look_light(t: T) -> None:
    words_look(t, "light", app_settings(themePresetName="light", themeVariant="forceLight"), 1, "#ffffffff",
               "#202020ff")


@scenario("links.words_look_dark", "links")
def words_look_dark(t: T) -> None:
    words_look(t, "dark", app_settings(themePresetName="dark", themeVariant="forceDark"), 1, "#1e1e22ff", "#e8e8e8ff")


@scenario("links.words_look_light_hidpi2", "links")
def words_look_light_hidpi2(t: T) -> None:
    words_look(t, "light2", app_settings(themePresetName="light", themeVariant="forceLight"), 2, "#ffffffff",
               "#202020ff")


@scenario("links.words_look_dark_hidpi2", "links")
def words_look_dark_hidpi2(t: T) -> None:
    words_look(t, "dark2", app_settings(themePresetName="dark", themeVariant="forceDark"), 2, "#1e1e22ff", "#e8e8e8ff")


@scenario("links.words_narrow_window", "links")
def words_narrow_window(t: T) -> None:
    """In a narrow window the popover stays inside it, and the word is linked all the same."""
    t.set_output_size(640)
    start_words(t)
    t.page_rect = (71, 59, 71 + PAGE_W - 1, 59 + PAGE_H - 1)   # it is wider than the window
    edit_here(t)
    open_popover(t)
    t.snap("popover")
    t.type("example.org")
    t.key("Return")
    t.settle(timeout=2, quiet=0.3)
    t.snap("linked")
    t.check(t.save(), "save")
    t.check(word_links(t.doc_path) == [("here", "https://example.org")], "the word is a link",
            str(word_links(t.doc_path)))


@scenario("links.words_export", "links")
def words_export(t: T) -> None:
    """Linked words are clickable in the exported PDF, with all and with some pages."""
    words_document(t, one_text(linked(WORDS, ("here", WEB), ("there", "#page=3"))))
    code, out = run(t, "doc.xopp", "-p", "all.pdf")
    t.check(code == 0, "export", out)
    if not shutil.which("qpdf"):
        t.note("no qpdf: the links in the PDF are not read (the unit tests do)")
        return
    found = pdf_links(t.work / "all.pdf")
    t.check(found == [[WEB, "page 3"], [], []], "both words are links", str(found))
    run(t, "doc.xopp", "-p", "some.pdf", "--export-range=1,2")
    found = pdf_links(t.work / "some.pdf")
    t.check(found == [[WEB], []], "the page that is not exported is no target", str(found))


@scenario("links.pdf_text", "links")
def pdf_text(t: T) -> None:
    """Select text of the PDF, "Link" in the bar, type an address: an underline that is a link; the words react."""
    pdf = t.work / "sample.pdf"
    make_pdf(pdf, pages=1, texts=["Link me please"])
    out = register_uri_handler(t)
    t.launch(pdf)
    t.tool("pdf_text")
    t.park_pointer()
    t.settle(timeout=8)
    time.sleep(1.0)
    r = t.page(t.settle(timeout=8))
    sc = (r[2] - r[0] + 1) / 612.0
    ty = int(r[1] + 80 * sc)
    left, right = int(r[0] + 74 * sc), int(r[0] + 330 * sc)
    plain = t.frame()
    t.drag([(left, ty), (right, ty)], step=6)
    t.settle(timeout=3)
    time.sleep(0.4)
    bar = t.settle()
    t.snap("bar", bar)
    t.check(frame_diff(plain, bar) > 4000, "the bar is shown")
    # The bar is found by its pink swatch; "Link" is the third mark in the row above
    ys, xs = np.nonzero((np.abs(bar[..., :3].astype(int) - (250, 162, 193)) <= 12).all(axis=-1))
    if len(xs) == 0:
        t.check(False, "the bar has a pink swatch")
        return
    t.click(int(np.median(xs)) + PINK_TO_LINK[0], int(np.median(ys)) + PINK_TO_LINK[1])
    opened = t.wait_for(lambda: frame_diff(bar, t.frame()) > 3000, 5)
    t.settle(timeout=2, quiet=0.3)
    t.snap("popover")
    t.check(opened, "the button opens the popover")
    t.type("xoppe2e://hit/pdf")
    t.key("Return")
    t.settle(timeout=3, quiet=0.4)
    t.park_pointer()
    t.settle(timeout=2, quiet=0.3)
    t.snap("linked")
    t.key("g")
    before = t.settle(timeout=2, quiet=0.3)
    t.move(left + 60, ty)
    time.sleep(0.1)
    t.move(left + 61, ty)
    hover = t.settle(timeout=2, quiet=0.3)
    t.snap("hover", hover)
    box = (left + 80, ty - 15, right - 20, ty + 5)
    t.check(frame_diff(region(before, *box), region(hover, *box), 12) > 200, "the words react, not only the line")
    t.click(left + 60, ty)
    t.check(t.wait_for(lambda: frame_diff(hover, t.frame()) > 8000, 6, 0.15), "a click asks to open the address")
    t.settle(timeout=2, quiet=0.3)
    t.snap("question")
    t.check(not out.exists(), "nothing is opened before the answer")
    t.key("Escape")
