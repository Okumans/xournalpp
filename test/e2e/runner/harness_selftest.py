"""Display-free checks of the scenario library and the entry script (part of `e2e.py --selftest`).

Each of them is a way the suite once reported success although something had gone wrong."""
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable
from pathlib import Path

import numpy as np

import e2elib

Check = Callable[[bool, str], None]


class _Session(e2elib.Session):
    """A session without compositor, bus or capture: only what a scenario context reads from it."""

    def __init__(self, art: Path) -> None:
        super().__init__(art, art, video=False)
        Path(self.rt).rmdir()

    def fresh_frame(self, timeout: float = 5.0) -> e2elib.Frame:
        return np.zeros((2, 2, 3), dtype=np.uint8)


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


def run(check: Check) -> None:
    with tempfile.TemporaryDirectory() as d:
        root = Path(d)
        for i, test in enumerate((_crashed_scenario, _replaced_app)):
            (root / str(i)).mkdir()
            test(check, root / str(i))
