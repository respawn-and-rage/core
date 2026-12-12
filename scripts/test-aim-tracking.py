#!/usr/bin/env python3
"""Exercise the local tracking lab's real movement, death and automatic respawn."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--render", action="store_true", help="Use Metal and capture the running target")
parser.add_argument("--fps", type=int, default=60)
parser.add_argument("--linear", action="store_true", help="Verify linear mouse input with a legacy profile at 50%% sensitivity")
args = parser.parse_args()
project = Path(__file__).resolve().parents[1]
engine = Path(os.environ.get("UE_ROOT", "/Users/Shared/Epic Games/UE_5.8"))
editor = engine / "Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
logs = project / "Saved/Testing"
logs.mkdir(parents=True, exist_ok=True)
log = logs / f"aim-tracking-{args.fps}{'-linear' if args.linear else ''}.log"
started = time.time()
command = [str(editor), str(project / "RespawnAndRage.uproject"),
           "/Game/EclipseRecoil/Maps/L_Depot?ERAimTrackingLab=1?EROfflineSky=1",
           "-game", "-unattended", "-nosound", "-NoSplash", "-Multiprocess", "-stdout",
           "-FullStdOutLogOutput", "-ERAimTrackingProbe", f"-ExecCmds=t.MaxFPS {args.fps}"]
command += (["-windowed", "-ResX=1280", "-ResY=720", "-ERAimTrackingCapture"]
            if args.render else ["-nullrhi"])
with tempfile.TemporaryDirectory() as temp, log.open("w") as output:
    if args.linear:
        ini = Path(temp) / "GameUserSettings.ini"
        # A stale maximum setting must have no effect on a fast turn or fine corrections.
        ini.write_text("[/Script/Engine.GameUserSettings]\nVersion=5\n"
                       "[EclipseRecoil.Input]\nMouseSensitivity=0.5\nMouseAcceleration=1\n")
        command.extend([f"-GameUserSettingsINI={ini}", "-ERLinearMouseProbe", "-ERInputAudit"])
        if args.render:
            command.append("-RenderOffscreen")
    result = subprocess.run(command, stdout=output, stderr=subprocess.STDOUT, timeout=100)
text = log.read_text(errors="replace")
print("\n".join(line for line in text.splitlines() if "ER_TRACKING_" in line))
print("Log:", log)
capture = logs / "AimTrackingLab.png"
captured = not args.render or (capture.exists() and capture.stat().st_mtime >= started)
raise SystemExit(0 if result.returncode == 0 and "ER_TRACKING_COMPLETE PASS" in text
                 and (not args.linear or ("ER_TRACKING_PASS linear_mouse_distance" in text
                                          and "ER_TRACKING_PASS linear_mouse_returns_to_origin" in text))
                 and "ER_TRACKING_FAIL" not in text and captured else 1)
