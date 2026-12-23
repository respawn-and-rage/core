#!/usr/bin/env python3
"""Exercise the local tracking lab's real movement, death and automatic respawn."""
import argparse
from bisect import bisect_right
import os
import re
import statistics
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--render", action="store_true", help="Use Metal and capture the running target")
parser.add_argument("--fps", type=int, default=60)
mode = parser.add_mutually_exclusive_group()
mode.add_argument("--clicks", action="store_true", help="Replay scoped clicks on moving targets")
mode.add_argument("--linear", action="store_true", help="Verify linear and fine mouse input using a temporary profile")
parser.add_argument("--presentation", action="store_true", help="Test clicks on frames actually presented by Metal in a visible Mac window")
parser.add_argument("--hedgehog", action="store_true", help="Run the presentation test with the optional HedgehogWSI presenter")
args = parser.parse_args()
if args.hedgehog:
    args.presentation = True
if args.presentation:
    if args.render or args.linear:
        parser.error("--presentation needs a visible window without screenshot capture")
    args.clicks = True
project = Path(__file__).resolve().parents[1]
engine = Path(os.environ.get("UE_ROOT", "/Users/Shared/Epic Games/UE_5.9"))
editor = engine / "Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
logs = project / "Saved/Testing"
logs.mkdir(parents=True, exist_ok=True)
suffix = "-linear" if args.linear else "-clicks" if args.clicks else ""
if args.presentation:
    suffix += "-presented"
if args.hedgehog:
    suffix += "-hedgehog"
if args.clicks and args.render:
    suffix += "-metal"
log = logs / f"aim-tracking-{args.fps}{suffix}.log"
started = time.time()
command = [str(editor), str(project / "RespawnAndRage.uproject"),
           "/Game/EclipseRecoil/Maps/L_Depot?ERAimTrackingLab=1?EROfflineSky=1",
           "-game", "-unattended", "-nosound", "-NoSplash", "-Multiprocess", "-stdout",
           "-FullStdOutLogOutput", "-ERAimTrackingProbe", f"-ExecCmds=t.MaxFPS {args.fps}"]
command += (["-windowed", "-ResX=1280", "-ResY=720", "-ERAimTrackingCapture"]
            if args.render else ["-nullrhi"])
if args.clicks:
    command[2] += "?Preset=sniper?Variant=offense"
    command.extend(["-ERTrackingClicks", "-ERAimTrackingNoJump"])
    if args.presentation:
        command.remove("-nullrhi")
        command.remove("-unattended")
        command.extend(["-windowed", "-WinX=160", "-WinY=150", "-ResX=1280", "-ResY=720", "-ERLabTiming"])
        if args.hedgehog:
            command.append("-ERHedgehogWSI")
    elif args.render:
        command.append("-RenderOffscreen")
with tempfile.TemporaryDirectory() as temp, log.open("w") as output:
    if args.clicks:
        command.append(f"-UserDir={temp}")
    if args.linear:
        ini = Path(temp) / "GameUserSettings.ini"
        # A stale maximum setting must have no effect on a fast turn or fine corrections.
        ini.write_text("[/Script/Engine.GameUserSettings]\nVersion=5\n"
                       "[EclipseRecoil.Input]\nMouseSensitivity=0.5\nMouseAcceleration=1\n")
        command.extend([f"-GameUserSettingsINI={ini}", "-ERLinearMouseProbe", "-ERInputAudit"])
        if args.render:
            command.append("-RenderOffscreen")
    if args.presentation:
        from presentation_window import activate_client
        with subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT) as result:
            try:
                activate_client(result, log)
                result.wait(timeout=120)
            finally:
                if result.poll() is None:
                    result.terminate()
    else:
        result = subprocess.run(command, stdout=output, stderr=subprocess.STDOUT, timeout=100)
    if args.clicks and args.render:
        for shot in (Path(temp) / "Saved/Testing").glob("TrackingClick*.png"):
            shutil.copyfile(shot, logs / f"{shot.stem}-{args.fps}.png")
text = log.read_text(errors="replace")
print("\n".join(line for line in text.splitlines() if "ER_TRACKING_" in line))
print("Log:", log)
if args.presentation:
    if args.hedgehog and ("ER_HEDGEHOG active=1" not in text or "ER_HEDGEHOG native fallback" in text):
        raise SystemExit("HedgehogWSI did not stay active during the test.")
    frames = [(int(i), float(a), float(b), float(c)) for i, a, b, c in re.findall(
        r"ER_PRESENT id=(\d+) start=([\d.]+) .*?acq=([\d.]+) shown=([\d.]+)", text)]
    warmup = min((a for _, a, _, _ in frames if a > 0), default=0) + 2
    samples = [(start, acquired, shown) for _, start, acquired, shown in frames
               if shown >= acquired >= start > warmup]
    if len(samples) < 30:
        raise SystemExit("Missing presentation data. Keep the game visible and the screen unlocked.")
    shown_frames = sorted((c, i) for i, _, _, c in frames if c > 0)
    shown_times = [c for c, _ in shown_frames]
    # Compare with the last completed simulation frame at tick entry.
    backlog = []
    for frame, start, _, _ in frames:
        index = bisect_right(shown_times, start) - 1
        if start > warmup and index >= 0:
            backlog.append(frame - 1 - shown_frames[index][1])
    if backlog:
        print(f"Median frame gap at tick entry: {statistics.median(backlog):g}")
    times = sorted(c for _, _, c in samples)
    if times[-1] > times[0]:
        print(f"Presented {(len(times)-1)/(times[-1]-times[0]):.1f} fps on average")
    for label, delays in [("Tick to drawable", [b-a for a,b,c in samples]),
                          ("Drawable to display", [c-b for a,b,c in samples]),
                          ("Tick to display", [c-a for a,b,c in samples])]:
        print(f"{label} ({len(samples)} frames) median {statistics.median(delays)*1000:.2f} ms, "
              f"p95 {statistics.quantiles(delays, n=100)[94]*1000:.2f} ms")
    visible = text.count("ER_VISIBLE_CLICK ")
    if visible != 4:
        raise SystemExit(f"Only {visible}/4 clicks resolved to a presented frame.")
captures = ([logs / f"TrackingClick{i}-{args.fps}.png" for i in range(1, 5)] if args.clicks
            else [logs / "AimTrackingLab.png"])
captured = not args.render or all(path.exists() and path.stat().st_mtime >= started for path in captures)
raise SystemExit(0 if result.returncode == 0 and "ER_TRACKING_COMPLETE PASS" in text
                 and (not args.clicks or text.count("ER_TRACKING_PASS scoped_click_matches_view") == 4)
                 and (not args.linear or ("ER_TRACKING_PASS linear_mouse_distance" in text
                                          and "ER_TRACKING_PASS linear_mouse_returns_to_origin" in text
                                          and "ER_TRACKING_PASS fine_mouse_response" in text))
                 and "ER_TRACKING_FAIL" not in text and captured else 1)
