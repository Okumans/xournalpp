"""Export from the command line: formats by option and extension, options, exit codes and messages."""
import shutil
import subprocess
from pathlib import Path

from e2elib import T, scenario, write_xopp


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
