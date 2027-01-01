"""Work which was only autosaved: offered after the program was killed, not after a normal end."""
import re
from pathlib import Path

from e2elib import AppSettings, T, frame_diff, read_xopp, scenario

# One minute is the shortest interval there is
AUTOSAVE: AppSettings = {"tools.current": "pen", "autosaveEnabled": "true", "autosaveTimeout": "1"}
WAYLAND_LOG = {"WAYLAND_DEBUG": "1"}


def records(t: T) -> list[str]:
    """What the program notes about its autosaves"""
    return sorted(p.name for p in (t.xdg / "state" / "xournalpp" / "autosaves").iterdir())


def title(t: T) -> str:
    """The window title the program has set last (it was started with WAYLAND_LOG)"""
    titles: list[str] = re.findall(r'xdg_toplevel[@#]\d+\.set_title\("([^"]*)"\)',
                                   (t.work / "app.log").read_text(errors="replace"))
    return titles[-1] if titles else ""


def draw_and_wait_for_autosave(t: T) -> tuple[Path, Path]:
    document = t.start(doc_name="Lecture 7.xopp", settings=AUTOSAVE)
    t.draw([(200, 150), (420, 150)])
    autosaved = t.work / ".Lecture 7.autosave.xopp"
    t.check(t.wait_for(lambda: len(read_xopp(autosaved).strokes) == 1, 80, 0.5), "the stroke is autosaved")
    t.settle(quiet=0.5)
    return document, autosaved


@scenario("file.killed_program_offers_its_autosave", "file")
def killed(t: T) -> None:
    """Draw, autosave, SIGKILL, start again: "Later" keeps the work, "Restore" brings it back with its old path."""
    document, autosaved = draw_and_wait_for_autosave(t)
    t.kill_app(hard=True)
    t.check(autosaved.exists() and len(records(t)) == 2, "the autosave and its record are left", str(records(t)))

    t.launch(settings=AUTOSAVE, keep_settings=True)
    t.park_pointer()
    t.settle(quiet=0.6)
    t.snap("question")
    question = t.frame()
    t.key("Escape")
    t.check(t.wait_for(lambda: frame_diff(question, t.frame()) > 20000, 4), "a question is shown, Escape closes it")
    t.check(autosaved.exists(), "Escape means later")
    t.kill_app(hard=True)

    t.launch(settings=AUTOSAVE, keep_settings=True, extra_env=WAYLAND_LOG)
    question = t.settle(quiet=0.6)
    t.key("Return")
    t.check(t.wait_for(lambda: frame_diff(question, t.frame()) > 20000, 4), "asked again, Return restores")
    t.settle(quiet=0.6)
    t.snap("restored")
    t.check("Lecture 7" in title(t) and "*" in title(t), "the title names the document and says it is changed", title(t))
    t.check(len(read_xopp(document).strokes) == 0 and autosaved.exists(), "nothing is written yet")

    t.doc_path = document
    t.check(t.save(), "Ctrl+S saves without a question")
    t.check(len(t.doc().strokes) == 1, "the stroke is in the document", str(len(t.doc().strokes)))
    t.check(not autosaved.exists() and records(t) == [], "nothing is left to offer", str(records(t)))
    t.check("*" not in title(t), "the document is saved", title(t))


@scenario("file.normal_quit_offers_nothing", "file")
def normal_quit(t: T) -> None:
    """Draw, autosave, quit without saving: the next start asks nothing."""
    document, autosaved = draw_and_wait_for_autosave(t)
    before = t.frame()
    t.quit_discard()
    t.check(t.wait_for(lambda: frame_diff(before, t.frame()) > 20000, 4), "asked whether to save")
    t.settle()
    t.snap("save-question")
    t.click(661, 416)  # "Discard"
    t.check(t.wait_exit(), "the program ends")
    t.check(not autosaved.exists() and records(t) == [], "nothing is left to offer", str(records(t)))
    t.check(len(read_xopp(document).strokes) == 0, "the document was not saved")

    t.launch(document, settings=AUTOSAVE, keep_settings=True)
    t.settle(quiet=0.6)
    t.snap("next-start")
    # A question would take the input
    t.page()
    t.draw([(200, 300), (420, 300)])
    t.check(t.save(), "no question at the next start: drawing and saving work at once")
    t.check(len(t.doc().strokes) == 1, "only the new stroke is there", str(len(t.doc().strokes)))


@scenario("file.killed_program_offers_text_being_typed", "file")
def killed_while_typing(t: T) -> None:
    """Type into a text box and never leave it: the autosave has the text, and it is there after SIGKILL and Restore."""
    document = t.start(doc_name="Lecture 7.xopp", settings=AUTOSAVE)
    autosaved = t.work / ".Lecture 7.autosave.xopp"
    t.tool("text")
    t.click(*t.pt(250, 200))
    t.settle(timeout=2, quiet=0.15)
    t.type("Not finished")
    t.check(t.wait_for(lambda: [x.text for x in read_xopp(autosaved).texts] == ["Not finished"], 80, 0.5),
            "the text is autosaved while the box is open")
    t.type(" yet")
    t.settle(quiet=0.5)
    t.snap("still-typing")
    t.kill_app(hard=True)
    t.check(len(read_xopp(document).texts) == 0, "the document itself was not written")

    t.launch(settings=AUTOSAVE, keep_settings=True)
    t.park_pointer()
    question = t.settle(quiet=0.6)
    t.key("Return")
    t.check(t.wait_for(lambda: frame_diff(question, t.frame()) > 20000, 4), "asked, Return restores")
    t.settle(quiet=0.6)
    t.snap("restored")
    t.doc_path = document
    t.check(t.save(), "Ctrl+S saves without a question")
    texts = [x.text for x in t.doc().texts]
    t.check(texts == ["Not finished"], "the text of the autosave is in the document", str(texts))


@scenario("file.start_deletes_what_killed_jobs_left", "file")
def jobs_of_killed_program(t: T) -> None:
    """A folder of a plugin's job whose program was killed is deleted at the next start, and nothing beside it."""
    jobs = t.xdg / "cache" / "xournalpp" / "plugin-jobs"
    left = jobs / "job-6f1c3a52-7d0e-4b43-9a53-0c1f6a2f9b11"
    (left / "media").mkdir(parents=True)
    (left / "media" / "a.txt").write_text("x")
    (jobs / (left.name + ".lock")).touch()
    other = jobs / "job-application"
    other.mkdir()
    t.launch()
    t.check(t.wait_for(lambda: [p.name for p in jobs.iterdir()] == [other.name], 10), "the folder and its lock are gone",
            str(sorted(p.name for p in jobs.iterdir())))
