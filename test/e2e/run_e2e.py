#!/usr/bin/env python3
"""Runner for the Xournal++ interactive E2E suite. Use scripts/e2e/run-e2e.sh as the entry point."""
import argparse
import html
import importlib
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import e2elib  # noqa: E402
from e2elib import Session, run_scenario  # noqa: E402

SCENARIO_MODULES = ["scenarios_core", "scenarios_tools", "scenarios_input", "scenarios_fork", "scenarios_ux",
                    "scenarios_keys", "scenarios_dialogs_latex", "scenarios_dialogs_small",
                    "scenarios_dialogs_prefs", "scenarios_dialogs_misc", "scenarios_papercolor",
                    "scenarios_print", "scenarios_pdflinks"]


def srt_time(s: float) -> str:
    ms = int(s * 1000)
    return f"{ms // 3600000:02d}:{ms // 60000 % 60:02d}:{ms // 1000 % 60:02d},{ms % 1000:03d}"


def build_video(art: Path, results, sess_start_offset: float = 0.0):
    raw = art / "e2e-raw.mp4"
    if not raw.exists():
        return None, None
    srt = art / "e2e.srt"
    with srt.open("w") as f:
        for i, r in enumerate(results, 1):
            f.write(f"{i}\n{srt_time(max(0, r.t_start))} --> {srt_time(r.t_end)}\n{r.name}  [{r.status}]\n\n")
    mp4 = art / "e2e.mp4"
    style = "FontName=DejaVu Sans,FontSize=12,Bold=1,PrimaryColour=&H00FFFFFF,OutlineColour=&H80000000,BorderStyle=3,Alignment=1,MarginV=76,MarginL=8"
    r = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", str(raw), "-vf",
                        f"subtitles={srt}:force_style='{style}'", "-c:v", "libx264", "-preset", "veryfast", "-crf", "24",
                        "-pix_fmt", "yuv420p", "-movflags", "+faststart", str(mp4)], capture_output=True)
    if r.returncode != 0 or not mp4.exists():
        shutil.copy(raw, mp4)
    # short GIF: whole run as a ~30 s timelapse, 640 px wide, 10 fps
    dur = 0.0
    p = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", str(mp4)],
                       capture_output=True, text=True)
    try:
        dur = float(p.stdout.strip())
    except ValueError:
        pass
    speed = max(1.0, dur / 30.0)
    gif = art / "e2e.gif"
    subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", str(mp4), "-vf",
                    f"setpts=PTS/{speed:.3f},fps=10,scale=640:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=96[p];"
                    f"[b][p]paletteuse=dither=bayer:bayer_scale=4", "-loop", "0", str(gif)], capture_output=True)
    try:
        raw.rename(art / "e2e-clean.mp4")     # un-subtitled capture, kept for re-processing
    except OSError:
        pass
    return (mp4 if mp4.exists() else None), (gif if gif.exists() else None)


def write_gallery(art: Path, results, meta, mp4, gif):
    css = """body{font:14px system-ui,sans-serif;margin:24px;background:#16181d;color:#e6e6e6}
    table{border-collapse:collapse;width:100%}td,th{padding:6px 10px;border-bottom:1px solid #333;text-align:left;vertical-align:top}
    .PASS{color:#4ade80}.FLAKY{color:#facc15}.FAIL{color:#f87171}.ERROR{color:#fbbf24}.SKIP{color:#9ca3af}
    .card{background:#1f2229;border-radius:8px;padding:12px;margin:16px 0}
    .shots img{height:170px;margin:4px;border:1px solid #444;border-radius:4px}
    code,pre{background:#0d0f12;padding:2px 5px;border-radius:3px;white-space:pre-wrap}a{color:#7cc4ff}h1,h2{font-weight:600}"""
    n = {k: sum(1 for r in results if r.status == k) for k in ("PASS", "FLAKY", "FAIL", "ERROR", "SKIP")}
    out = [f"<!doctype html><meta charset=utf-8><title>Xournal++ E2E</title><style>{css}</style>",
           f"<h1>Xournal++ interactive E2E</h1><p>{html.escape(meta['when'])} &middot; build <code>{html.escape(meta['build'])}</code>"
           f" &middot; renderer <code>{html.escape(meta['renderer'])}</code></p>",
           f"<p><b class=PASS>{n['PASS']} pass</b> &middot; <b class=FLAKY>{n['FLAKY']} flaky</b> &middot; <b class=FAIL>{n['FAIL']} fail</b> &middot; "
           f"<b class=ERROR>{n['ERROR']} error</b> &middot; <b class=SKIP>{n['SKIP']} skip</b></p>"]
    if mp4:
        out.append(f'<video src="{mp4.name}" controls width="960"></video>')
    if gif:
        out.append(f'<p><a href="{gif.name}">e2e.gif</a> &middot; <a href="{mp4.name if mp4 else "#"}">e2e.mp4</a> '
                   f'&middot; <a href="results.json">results.json</a></p>')
    out.append("<table><tr><th>Scenario</th><th>Group</th><th>Status</th><th>Checks</th><th>Time</th></tr>")
    for r in results:
        ok = sum(1 for c in r.checks if c["ok"])
        out.append(f"<tr><td><a href='#{html.escape(r.name)}'>{html.escape(r.name)}</a></td><td>{r.group}</td>"
                   f"<td class={r.status}>{r.status}</td><td>{ok}/{len(r.checks)}</td><td>{r.seconds:.1f}s</td></tr>")
    out.append("</table>")
    for r in results:
        out.append(f"<div class=card id='{html.escape(r.name)}'><h2>{html.escape(r.name)} <span class={r.status}>{r.status}</span></h2>")
        out.append("<ul>")
        for c in r.checks:
            out.append(f"<li class={'PASS' if c['ok'] else 'FAIL'}>{'PASS' if c['ok'] else 'FAIL'}: {html.escape(c['msg'])}"
                       + (f" <code>{html.escape(str(c['detail']))}</code>" if c["detail"] else "") + "</li>")
        out.append("</ul>")
        for note in r.notes:
            out.append(f"<p><i>note: {html.escape(note)}</i></p>")
        if r.error:
            out.append(f"<pre>{html.escape(r.error)}</pre>")
        out.append("<div class=shots>")
        for label, path in r.shots:
            out.append(f"<a href='{html.escape(path)}' title='{html.escape(label)}'><img loading=lazy src='{html.escape(path)}'></a>")
        out.append("</div></div>")
    (art / "index.html").write_text("\n".join(out))


def summary_table(results) -> str:
    w = max(len(r.name) for r in results) if results else 10
    lines = [f"{'SCENARIO'.ljust(w)}  GROUP   STATUS  CHECKS  TIME", "-" * (w + 34)]
    for r in results:
        ok = sum(1 for c in r.checks if c["ok"])
        lines.append(f"{r.name.ljust(w)}  {r.group.ljust(6)}  {r.status.ljust(6)}  {f'{ok}/{len(r.checks)}'.ljust(6)}  {r.seconds:5.1f}s")
    n = {k: sum(1 for r in results if r.status == k) for k in ("PASS", "FLAKY", "FAIL", "ERROR", "SKIP")}
    lines.append("-" * (w + 34))
    lines.append(f"TOTAL {len(results)}: PASS={n['PASS']} FLAKY={n['FLAKY']} FAIL={n['FAIL']} ERROR={n['ERROR']} SKIP={n['SKIP']}")
    return "\n".join(lines)


def compare(a: Path, b: Path) -> int:
    ra = {r["name"]: r for r in json.loads(Path(a).read_text())["results"]}
    rb = {r["name"]: r for r in json.loads(Path(b).read_text())["results"]}
    diffs = 0
    for name in sorted(set(ra) | set(rb)):
        sa, sb = ra.get(name, {}).get("status"), rb.get(name, {}).get("status")
        ca = [(c["msg"], c["ok"]) for c in ra.get(name, {}).get("checks", [])]
        cb = [(c["msg"], c["ok"]) for c in rb.get(name, {}).get("checks", [])]
        if sa != sb or ca != cb:
            diffs += 1
            print(f"DIFF {name}: {sa} -> {sb}")
            for x in set(ca) ^ set(cb):
                print("    ", x)
    print(f"stability: {len(ra)} vs {len(rb)} scenarios, {diffs} differing")
    return 1 if diffs else 0


def default_jobs() -> int:
    """Parallel sessions: each runs its own compositor + app, so stay well below the core count."""
    env = os.environ.get("XOPP_E2E_JOBS")
    if env:
        return max(1, int(env))
    return max(1, min(4, (os.cpu_count() or 2) // 2))


def previous_timings(art: Path) -> dict:
    """Scenario durations of the last run (to balance the shards); empty if there is none."""
    try:
        return {r["name"]: r["seconds"] for r in json.loads((art / "results.json").read_text())["results"]}
    except (OSError, ValueError, KeyError):
        return {}


def make_shards(names, jobs, timings):
    """Longest-first greedy split into `jobs` shards of similar total duration (unknown scenarios count 10 s)."""
    shards = [[] for _ in range(jobs)]
    load = [0.0] * jobs
    for n in sorted(names, key=lambda n: -timings.get(n, 10.0)):
        k = load.index(min(load))
        shards[k].append(n)
        load[k] += timings.get(n, 10.0)
    order = {n: i for i, n in enumerate(names)}
    return [sorted(sh, key=order.get) for sh in shards if sh]


def run_shards(a, art: Path, shards, tag="") -> list:
    """Run each shard in its own runner process (own compositor, bus and app) and merge the results."""
    procs = []
    lock = threading.Lock()

    def pump(k, proc):
        for line in proc.stdout:
            if line.startswith("[e2e] ") or line.startswith("        "):
                with lock:
                    print(f"[{k}] {line}", end="", flush=True)

    threads = []
    for k, names in enumerate(shards):
        out = art / "shards" / f"{tag}{k}"
        names_file = art / "shards" / f"{tag}{k}.txt"
        names_file.parent.mkdir(parents=True, exist_ok=True)
        names_file.write_text("\n".join(names) + "\n")
        cmd = [sys.executable, "-I", "-B", str(Path(__file__).resolve()), "--build-dir", a.build_dir,
               "--src-dir", a.src_dir or "", "--out", str(out), "--no-video", "--allow-fail", "--jobs", "1",
               "--names-file", str(names_file), "--fps", str(a.fps)]
        if a.inject:
            cmd += ["--inject", a.inject]
        if a.renderer:
            cmd += ["--renderer", a.renderer]
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
        procs.append(proc)
        th = threading.Thread(target=pump, args=(k, proc), daemon=True)
        th.start()
        threads.append(th)
    for proc, th in zip(procs, threads):
        proc.wait()
        th.join()

    merged = {}
    for k in range(len(shards)):
        out = art / "shards" / f"{tag}{k}"
        for sub in ("shots", "work"):
            src = out / sub
            if src.exists():
                (art / sub).mkdir(exist_ok=True)
                for child in src.iterdir():
                    dest = art / sub / child.name
                    if dest.exists():
                        shutil.rmtree(dest)
                    shutil.move(str(child), str(dest))
        try:
            data = json.loads((out / "results.json").read_text())["results"]
        except (OSError, ValueError, KeyError):
            data = []
        for r in data:
            merged[r["name"]] = r
        for missing in set(shards[k]) - {r["name"] for r in data}:
            merged[missing] = {"name": missing, "group": "?", "status": "ERROR", "seconds": 0.0, "checks": [],
                               "shots": [], "notes": [],
                               "error": f"shard {k} did not report this scenario; see {out / 'cage.log'}"}
    return [merged[n] for shard in shards for n in shard if n in merged]


def as_result(d) -> SimpleNamespace:
    return SimpleNamespace(name=d["name"], group=d["group"], status=d["status"], seconds=d["seconds"],
                           checks=d["checks"], shots=[tuple(x) for x in d["shots"]], error=d.get("error"),
                           notes=d.get("notes", []), t_start=0.0, t_end=0.0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build-dir")
    ap.add_argument("--src-dir")
    ap.add_argument("--inject", default=None, help="path of the xopp-inject helper")
    ap.add_argument("--filter", default="", help="regex or substring on scenario name / group")
    ap.add_argument("--out", default=None, help="artifact dir (default <build>/e2e-artifacts)")
    ap.add_argument("--no-video", action="store_true")
    ap.add_argument("--fps", type=int, default=20)
    ap.add_argument("--renderer", default=os.environ.get("XOPP_E2E_GSK_RENDERER"),
                    help="force GSK_RENDERER for the app (ngl|gl|vulkan|cairo); default: GTK's choice")
    ap.add_argument("--allow-fail", action="store_true", help="exit 0 even if scenarios FAIL (ERRORs still fail)")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--compare", nargs=2, metavar=("A.json", "B.json"))
    ap.add_argument("-j", "--jobs", type=int, default=None,
                    help="parallel sessions (default: XOPP_E2E_JOBS or min(4, cores/2)); video needs --jobs 1")
    ap.add_argument("--no-retry", action="store_true",
                    help="parallel runs: do not re-run failed scenarios alone to tell load flakes from failures")
    ap.add_argument("--fail-on-flaky", action="store_true",
                    help="exit non-zero if a scenario failed in the parallel run and only passed on the solo retry (FLAKY)")
    ap.add_argument("--names-file", default=None, help=argparse.SUPPRESS)  # exact scenario list (shard workers)
    a = ap.parse_args()
    if a.compare:
        sys.exit(compare(*a.compare))

    for m in SCENARIO_MODULES:
        if (HERE / f"{m}.py").exists():
            importlib.import_module(m)
    sel = [s for s in e2elib.SCENARIOS if not a.filter or re.search(a.filter, s[0]) or re.search(a.filter, s[1])]
    if a.names_file:
        wanted = set(Path(a.names_file).read_text().split())
        sel = [s for s in sel if s[0] in wanted]
    if a.list:
        for n, g, _ in sel:
            print(f"{g:6} {n}")
        return
    if not sel:
        print("no scenario matches", a.filter)
        sys.exit(2)

    build = Path(a.build_dir).resolve()
    art = Path(a.out).resolve() if a.out else build / "e2e-artifacts"
    timings = previous_timings(art)
    if art.exists():
        shutil.rmtree(art)
    art.mkdir(parents=True)

    jobs = a.jobs if a.jobs is not None else default_jobs()
    jobs = max(1, min(jobs, len(sel)))
    if jobs > 1:
        return finish_parallel(a, build, art, sel, jobs, timings)

    sess = Session(build, art, video=not a.no_video, fps=a.fps, renderer=a.renderer, inject=a.inject)
    results = []
    try:
        sess.start()
        print(f"[e2e] compositor up (cage headless {e2elib.SCREEN_W}x{e2elib.SCREEN_H}), {len(sel)} scenarios", flush=True)
        for name, group, fn in sel:
            r = run_scenario(sess, name, group, fn, art)
            results.append(r)
            ok = sum(1 for c in r.checks if c["ok"])
            print(f"[e2e] {r.status:5} {name} ({ok}/{len(r.checks)} checks, {r.seconds:.1f}s)", flush=True)
            for c in r.checks:
                if not c["ok"]:
                    print(f"        FAIL: {c['msg']} {c['detail']}", flush=True)
            if r.error:
                print("        " + r.error.strip().splitlines()[0], flush=True)
    finally:
        sess.stop()

    mp4, gif = (None, None)
    if not a.no_video:
        mp4, gif = build_video(art, results)
    report(a, build, art, results, mp4, gif)


def report(a, build: Path, art: Path, results, mp4=None, gif=None, extra=""):
    meta = {"when": time.strftime("%Y-%m-%d %H:%M:%S"), "build": str(build), "renderer": a.renderer or "default"}
    (art / "results.json").write_text(json.dumps({"meta": meta, "results": [
        {"name": r.name, "group": r.group, "status": r.status, "seconds": round(r.seconds, 2), "checks": r.checks,
         "shots": r.shots, "error": r.error, "notes": r.notes} for r in results]}, indent=1))
    write_gallery(art, results, meta, mp4, gif)
    table = summary_table(results) + extra
    (art / "summary.txt").write_text(table + "\n")
    print("\n" + table)
    print(f"\nartifacts: {art}\n  gallery: {art / 'index.html'}\n  video:   {mp4}\n  gif:     {gif}")
    bad = [r for r in results if r.status == "ERROR" or (r.status == "FAIL" and not a.allow_fail)
           or (r.status == "FLAKY" and a.fail_on_flaky)]
    sys.exit(1 if bad else 0)


def finish_parallel(a, build: Path, art: Path, sel, jobs: int, timings):
    names = [n for n, _, _ in sel]
    shards = make_shards(names, jobs, timings)
    if not a.no_video:
        print("[e2e] parallel run: no video (use --jobs 1 for the recording)", flush=True)
    t0 = time.monotonic()
    print(f"[e2e] {len(names)} scenarios in {len(shards)} parallel sessions "
          f"({', '.join(str(len(s)) for s in shards)})", flush=True)
    results = [as_result(d) for d in run_shards(a, art, shards)]
    wall = time.monotonic() - t0

    extra = ""
    failed = [r.name for r in results if r.status in ("FAIL", "ERROR")]
    if failed and not a.no_retry:
        # Many scenarios are timing sensitive; run the failures again, one at a time, to tell load flakes apart.
        print(f"[e2e] re-running {len(failed)} failed scenario(s) alone", flush=True)
        retry = {d["name"]: d for d in run_shards(a, art, [failed], tag="retry-")}
        flaky = []
        for i, r in enumerate(results):
            again = retry.get(r.name)
            if again and again["status"] == "PASS":
                again = dict(again)
                again["status"] = "FLAKY"  # visible in the summary/gallery, but not fatal unless --fail-on-flaky
                again["notes"] = list(again.get("notes", [])) + ["failed in the parallel run, passed alone"]
                results[i] = as_result(again)
                flaky.append(r.name)
            elif again:
                results[i] = as_result(again)
        if flaky:
            extra = "\nFLAKY (failed in the parallel run, passed alone): " + ", ".join(flaky)
            if a.fail_on_flaky:
                extra += "\n--fail-on-flaky: flaky scenarios count as failures"
    extra += f"\nwall time {wall:.0f}s with {len(shards)} sessions"
    report(a, build, art, results, extra=extra)


if __name__ == "__main__":
    main()
