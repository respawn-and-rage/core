#!/usr/bin/env python3
"""Compare native Metal and HedgehogWSI in the visible Mac Development game."""
import argparse
import csv
from pathlib import Path
import math
import os
import re
import statistics
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
ENGINE = Path(os.environ.get("UE_ROOT", "/Users/Shared/Epic Games/UE_5.9"))
EDITOR = ENGINE / "Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
MAP = ("/Game/EclipseRecoil/Maps/L_CentralBuilding?MapSeed=8318?MapCrossing=3"
       "?ERFullArsenalTest=1?ERAlphaBots=0?EROmegaBots=0?Name=Bench?Team=1")
# Keep resolution fixed for presenter comparisons, independent of the preset's governor.
SETTINGS = ("Defaults=0 Automatic=0 Scale=67 Antialiasing=0 GI=0 Shadows=1 Reflections=0 "
            "MotionBlur=0 DepthOfField=0 Effects=0 Textures=1 PostProcess=0 FrameCap=4")
PROFILE = "-ini:GameUserSettings:" + ",".join(
    "[EclipseRecoil.Performance]:" + setting for setting in SETTINGS.split())


def run(path, display, hedgehog, fullscreen=False, size="1280x720", secondary=100, exclusive=None, seconds=16):
    print("Running", path.stem, display, flush=True)
    with tempfile.TemporaryDirectory(prefix="rr-hwsi-") as user, path.open("x") as log:
        commands = ("rhi.Metal.NonBlockingPresent 0,rhi.Metal.NonBlockingPresent,t.MaxFPS,"
                    "r.VSync 0,r.VSync,r.DynamicGlobalIlluminationMethod,r.ScreenPercentage,r.OneFrameThreadLag,"
                    "rhi.Metal.SupportsIntermediateBackBuffer")
        if secondary != 100:
            commands += f",r.SecondaryScreenPercentage.GameViewport {secondary},r.SecondaryScreenPercentage.GameViewport"
        command = [
            str(EDITOR), str(ROOT / "RespawnAndRage.uproject"), MAP, "-game",
            "-WinX=40", "-WinY=70", "-unattended", "-nosound",
            "-NoSplash", "-NoCrashDialog", "-NoBugIt", "-NoAutoSubmit", "-NoLiveCoding",
            "-NoScreenMessages", "-NoVSync", "-EROutdoorLightingSeed=42", "-ERPerformanceAudit",
            "-ERLabTiming", "-ERInputAudit", "-stdout", "-FullStdOutLogOutput", "-llm",
            "-UserDir=" + user, PROFILE, f"-Seconds={seconds+8}", "-FixedSeed", "-NoCrashReporter",
            "-NoCrashReports", "-ini:Engine:[CrashReportClient]:bSendUnattendedBugReports=false",
            "-ExecCmds=" + commands, "-ERPresentBench=" + display,
        ]
        if fullscreen or exclusive:
            # Unreal's wf mode replaces the requested size with the desktop dimensions.
            command.append("-Res=1280x720wf")
            if exclusive:
                command.append("-ERBenchExclusive")
        else:
            width, height = size.split("x")
            command.extend(["-windowed", "-ResX=" + width, "-ResY=" + height, "-ForceRes"])
        if hedgehog:
            command.append("-ERHedgehogWSI")
        subprocess.run(command, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT, timeout=seconds+144, check=True)


def percentile(values, fraction):
    return sorted(values)[math.ceil(len(values) * fraction) - 1]


def measure(path, display, hedgehog, fullscreen=False, size="1280x720", secondary=100, exclusive=None, seconds=16):
    text = path.read_text(errors="replace")
    screen = re.search(r"ER_BENCH display=(\d+) builtin=(\d+) maxHz=(\d+) size=(\d+x\d+)"
                       r"(?: mode=(\d+) cocoa_fullscreen=(\d+))?", text)
    if not screen or int(screen[2]) != (display == "internal"):
        raise ValueError(f"{path}: wrong monitor")
    if exclusive:
        if (screen[5], screen[6]) != ("0", "1") or screen[4] != exclusive:
            raise ValueError(f"{path}: expected exclusive fullscreen at {exclusive}, got {screen[0]}")
        desktop = re.search(r"ER_DESKTOP display=(\d+) mode_id=(\d+) shielded=1", text)
        modes = re.findall(r"ER_EXCLUSIVE display=(\d+) mode_id=(\d+) pixels=(\d+x\d+) hz=([\d.]+)", text)
        if not desktop or desktop[1] != screen[1] or len(modes) < seconds + 4 or len(set(modes)) != 1 or (
                modes[0][:3] != (screen[1], desktop[2], exclusive)):
            raise ValueError(f"{path}: exclusive display mode is unconfirmed or changed during the run")
    elif fullscreen:
        if (screen[5], screen[6]) != ("1", "1"):
            raise ValueError(f"{path}: expected the game's WindowedFullscreen mode")
    elif screen[4] != size or (screen[5], screen[6]) not in ((None, None), ("2", "0")):
        raise ValueError(f"{path}: wrong window size or mode")
    required = ['t.MaxFPS = "0"', 'r.VSync = "0"', 'rhi.Metal.NonBlockingPresent = "0"',
                'r.DynamicGlobalIlluminationMethod = "0"', 'fraction=0.670', 'lighting_seed=42',
                'ER_LAB_STOP', 'LogExit: Exiting.']
    overrides = re.findall(r'\]r\.SecondaryScreenPercentage\.GameViewport = "([\d.]+)"', text)
    if (set(map(float, overrides)) if overrides else {100}) != {secondary}:
        raise ValueError(f"{path}: unexpected secondary screen percentage")
    if any(key not in text for key in required) or 'ER_HEDGEHOG native fallback' in text or (
            'ER_HEDGEHOG active=1' in text) != hedgehog:
        raise ValueError(f"{path}: incomplete run or unexpected presenter/profile")
    poses = re.findall(r"ER_INPUT_AUDIT .*?pos=(\S+).*?aim=(\S+)", text)
    if len(poses) < 100 or set(poses[-150:]) != {("-972.3,1774.1,94.7", "0.0,-90.0")}:
        raise ValueError(f"{path}: benchmark camera moved")
    frames = []
    for line in text.splitlines():
        if "ER_PRESENT id=" in line:
            frames.append({k: float(v) for k, v in re.findall(r"(\w+)=([\d.]+)", line)})
    # A superseded frame's receipt can precede an older frame's display callback.
    frames.sort(key=lambda f: f["id"])
    if not frames or frames[-1]["rt"] - frames[0]["rt"] < seconds + 7:
        raise ValueError(f"{path}: too few seconds of presentation data")
    start = frames[0]["rt"] + 6
    sample = [f for f in frames if start <= f["rt"] < start + seconds]
    shown = [f for f in sample if f["shown"] > 0]
    if len(shown) < 100 or len(sample) != sample[-1]["id"] - sample[0]["id"] + 1:
        raise ValueError(f"{path}: missing frame receipts or occluded window")
    timestamps = sorted(f["shown"] for f in shown)
    if timestamps[-1] - timestamps[0] < seconds - .5:
        raise ValueError(f"{path}: window hidden during sampling")
    intervals = [(b-a)*1000 for a,b in zip(timestamps, timestamps[1:])]
    age = [(f["shown"]-f["rt"])*1000 for f in shown]
    waits = [(f["acq"]-f["req"])*1000 for f in sample]
    # Native acquisition returns a drawable. Hedgehog returns a private slot.
    # Split the total at that boundary, using the same displayed frames for both means.
    before = [(f["acq"]-f["rt"])*1000 for f in shown]
    after = [(f["shown"]-f["acq"])*1000 for f in shown]
    rates = re.findall(r"ER_REFRESH rate=([\d.]+) target_ms=([\d.]+)", text)
    sync = set(re.findall(r"ue_sync=(\d) output_sync=(\d) size=(\d+x\d+)", text))
    if screen[5] and (len(sync) != 1 or next(iter(sync))[2] != screen[4]):
        raise ValueError(f"{path}: missing or unstable Metal layer settings")
    ue_sync, output_sync, _ = next(iter(sync), ("", "", ""))
    if exclusive and (ue_sync, output_sync) != ("0", "0"):
        raise ValueError(f"{path}: exclusive Metal output is still synchronized")
    gpu = [float(ms) for ms in re.findall(r"ER_RENDER_POLICY gpu=([\d.]+)", text)]
    if len(gpu) < 6 + seconds or not rates:
        raise ValueError(f"{path}: insufficient GPU or refresh samples")
    row = dict(run=path.stem, display=display, presenter="Hedgehog" if hedgehog else "Metal",
               mode="Fullscreen" if exclusive else "WindowedFullscreen" if fullscreen else "Windowed", size=screen[4],
               secondary_pct=secondary, ue_sync=ue_sync, output_sync=output_sync,
               gpu_median_ms=statistics.median(gpu[6:6+seconds]),
               display_id=screen[1], max_hz=screen[3],
               display_link_hz=statistics.median(float(pair[0]) for pair in rates),
               target_ms=statistics.median(float(pair[1]) for pair in rates),
               seconds=seconds, frames=len(sample), presented=len(shown),
               engine_fps=(len(sample)-1)/(sample[-1]["rt"]-sample[0]["rt"]),
               presented_fps=(len(shown)-1)/(timestamps[-1]-timestamps[0]),
               interval_p99_ms=percentile(intervals, .99), acquire_mean_ms=statistics.mean(waits),
               render_to_acquired_mean_ms=statistics.mean(before),
               acquired_to_present_mean_ms=statistics.mean(after),
               render_to_present_median_ms=statistics.median(age),
               render_to_present_p95_ms=percentile(age, .95))
    if exclusive:
        row.update(desktop_mode_id=modes[0][1], desktop_hz=float(modes[0][3]))
    return {k: round(v, 3) if isinstance(v, float) else v for k,v in row.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--display", choices=["internal", "external", "both"], default="both")
    geometry = parser.add_mutually_exclusive_group()
    geometry.add_argument("--fullscreen", action="store_true", help="Use the game's fullscreen mode on the primary display")
    geometry.add_argument("--exclusive", metavar="WIDTHxHEIGHT",
                          help="Enter exclusive fullscreen and verify the current desktop pixel dimensions")
    geometry.add_argument("--size", default="1280x720", help="Windowed drawable size, for example 2560x1440")
    parser.add_argument("--secondary-percent", type=int, default=100,
                        help="Scale the scene output before upscaling to the display, keeping the UI at full size")
    parser.add_argument("--seconds", type=int, default=16, help="Sample duration after warm-up (minimum 16)")
    parser.add_argument("--single-pair", action="store_true", help="Run only the first Metal/Hedgehog pair")
    parser.add_argument("--analyze", type=Path, help="Recompute results from an existing log directory")
    args = parser.parse_args()
    if args.seconds < 16:
        parser.error("--seconds must be at least 16")
    if not 1 <= args.secondary_percent <= 100:
        parser.error("--secondary-percent must be between 1 and 100")
    if (args.fullscreen or args.exclusive) and args.display == "both":
        parser.error("Select the primary display with --display internal or --display external for fullscreen")
    if not re.fullmatch(r"[1-9]\d*x[1-9]\d*", args.size if args.exclusive is None else args.exclusive):
        parser.error("Expected WIDTHxHEIGHT")
    out = args.analyze or ROOT / "Saved/Testing/Hedgehog" / time.strftime("%Y%m%d-%H%M%S")
    if not args.analyze:
        out.mkdir(parents=True)
    displays = ["internal", "external"] if args.display == "both" else [args.display]
    results = []
    for repeat, order in enumerate(["AB"] if args.single_pair else ["AB", "BA"], 1):
        for display in displays:
            for mode in order:
                path = out / f"{display[0]}{mode}{repeat}.log"
                case = (path, display, mode == "B", args.fullscreen, args.size, args.secondary_percent,
                        args.exclusive, args.seconds)
                if not args.analyze:
                    run(*case)
                results.append(measure(*case))
                print(results[-1], flush=True)
        displays.reverse()
    for display in displays:
        targets = {(r["display_id"], r["size"], r["max_hz"], r.get("desktop_mode_id"), r.get("desktop_hz"))
                   for r in results if r["display"] == display}
        if len(targets) != 1:
            raise ValueError(f"{display} display changed between runs")
    with (out / "results.csv").open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=results[0])
        writer.writeheader()
        writer.writerows(results)
    print(out / "results.csv")


if __name__ == "__main__":
    main()
