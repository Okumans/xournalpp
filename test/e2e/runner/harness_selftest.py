"""Display-free checks of the scenario library and the entry script (part of `e2e.py --selftest`).

Each of them is a way the suite once reported success although something had gone wrong."""
import importlib.util
import subprocess
import sys
import tempfile
import time
import types
from collections.abc import Callable
from pathlib import Path
from unittest import mock

import numpy as np

import e2elib

from . import worker

Check = Callable[[bool, str], None]
ENTRY = Path(__file__).resolve().parents[3] / "scripts" / "e2e" / "e2e.py"


class _Session(e2elib.Session):
    """A session without compositor, bus or capture: only what a scenario context reads from it."""

    def __init__(self, art: Path) -> None:
        super().__init__(art, art, video=False)
        Path(self.rt).rmdir()

    def fresh_frame(self, timeout: float = 5.0) -> e2elib.Frame:
        return np.zeros((2, 2, 3), dtype=np.uint8)


class _Deaf(e2elib.T):
    """An application which does not react to Ctrl+S."""

    def combo(self, spec: str) -> None:
        pass


def _dies_by_signal() -> subprocess.Popen[bytes]:
    # SIGKILL leaves no core dump behind
    app = subprocess.Popen([sys.executable, "-c", "import os, signal; os.kill(os.getpid(), signal.SIGKILL)"])
    app.wait()
    return app


def _crashed_scenario(check: Check, art: Path) -> None:
    def crashes_after_its_checks(t: e2elib.T) -> None:
        t.check(True, "the last check passes")
        t.app = _dies_by_signal()

    res = e2elib.run_scenario(_Session(art), "selftest.crash", "selftest", crashes_after_its_checks, art)
    check(res.status == "FAIL", f"an application which crashed after the last check fails the scenario (got {res.status})")


def _replaced_app(check: Check, art: Path) -> None:
    def crashes_then_goes_on(t: e2elib.T) -> None:
        t.app = _dies_by_signal()
        t.kill_app()
        t.check(True, "a check")

    res = e2elib.run_scenario(_Session(art), "selftest.crash_kill", "selftest", crashes_then_goes_on, art)
    check(res.status == "FAIL", f"kill_app() does not hide an earlier crash (got {res.status})")

    def kills_on_purpose(t: e2elib.T) -> None:
        t.app = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
        t.kill_app()
        t.check(True, "a check")

    res = e2elib.run_scenario(_Session(art), "selftest.kill", "selftest", kills_on_purpose, art)
    check(res.status == "PASS", f"an application the scenario stopped itself is no crash (got {res.status})")


def _failed_save(check: Check, art: Path) -> None:
    t = _Deaf(_Session(art), "selftest.save", "selftest", art / "shots", art / "work")
    t.save(timeout=0.05)
    check(t.res.status == "FAIL", "a save which wrote nothing fails the scenario, whether or not the caller looks")


def _stopped_capture(check: Check, art: Path) -> None:
    sess = e2elib.Session(art, art, video=False)
    Path(sess.rt).rmdir()
    sess.frame = np.zeros((2, 2, 3), dtype=np.uint8)
    sess.frame_t0 = time.monotonic()  # the capture delivered this frame and then stopped
    try:
        sess.fresh_frame(timeout=0.05)
        stale = True
    except RuntimeError:
        stale = False
    check(not stale, "fresh_frame() does not hand out an old frame when capturing has stopped")


def _missing_module(check: Check) -> None:
    with mock.patch.object(worker, "SCENARIO_MODULES", [*worker.SCENARIO_MODULES, "scenarios_no_such_module"]):
        try:
            worker.load_scenarios(Path(e2elib.__file__).parent)
            silent = True
        except ModuleNotFoundError:
            silent = False
    check(not silent, "a listed scenario module which does not exist is an error")


def _exit_code(error: ImportError) -> object:
    """What e2e.py does when loading the runner raises `error`: its exit code, or the error itself."""
    spec = importlib.util.spec_from_file_location("e2e_entry", ENTRY)
    assert spec is not None and spec.loader is not None
    entry = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(entry)

    class Broken(types.ModuleType):
        def __getattr__(self, name: str) -> object:
            raise error

    stub = Broken("runner.cli")
    package = sys.modules["runner"]
    with mock.patch.dict(sys.modules, {"runner.cli": stub}), mock.patch.object(package, "cli", stub, create=True), \
            mock.patch.object(sys, "argv", ["e2e.py"]):
        try:
            entry.main()
        except SystemExit as e:
            return e.code
        except ImportError as e:
            return e
    return None


def _import_errors(check: Check) -> None:
    broken = _exit_code(ImportError("cannot import name 'no_such_helper' from 'e2elib'", name="e2elib"))
    check(broken != 77, "a broken import in the suite is not reported as skipped")
    missing = _exit_code(ModuleNotFoundError("No module named 'psutil'", name="psutil"))
    check(missing == 77, f"a missing dependency is still reported as skipped (got {missing})")


def run(check: Check) -> None:
    with tempfile.TemporaryDirectory() as d:
        root = Path(d)
        for i, test in enumerate((_crashed_scenario, _replaced_app, _failed_save, _stopped_capture)):
            (root / str(i)).mkdir()
            test(check, root / str(i))
    _missing_module(check)
    _import_errors(check)
