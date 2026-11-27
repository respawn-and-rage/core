#!/usr/bin/env python3
"""Run Ruins layout and physical collision automation in the Unreal Editor."""

import argparse
import os
from pathlib import Path
import re
import subprocess

from outdoor_probe import run_game


parser = argparse.ArgumentParser(description=__doc__)
mode = parser.add_mutually_exclusive_group()
mode.add_argument('--game', action='store_true', help='Walk a full crossing with the game pawn')
mode.add_argument('--network', action='store_true', help='Also verify initial and late loopback clients')
mode.add_argument('--render', action='store_true', help='Capture the arena, bridge and canal in Metal')
parser.add_argument('--seed', type=int, default=42)
parser.add_argument('--team-size', type=int, choices=range(1, 17), default=2)
parser.add_argument('--port', type=int, default=17999)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
editor = (Path(os.environ.get('UE_ROOT', '/Users/Shared/Epic Games/UE_5.8'))
          / 'Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor')
out = root / 'Saved/Testing'
out.mkdir(parents=True, exist_ok=True)
common = [str(editor), str(root / 'RespawnAndRage.uproject'), '-nosound',
          '-unattended', '-NoSplash', '-Multiprocess', '-stdout', '-FullStdOutLogOutput']


if args.game or args.network or args.render:
    raise SystemExit(0 if run_game("Ruins", ("Overview", "Bridge", "Canal"), args, root, out, common) else 1)

log = out / 'ruins-automation.log'
with log.open('w') as handle:
    result = subprocess.run(
        common + ['/Engine/Maps/Entry', '-nullrhi', '-ERMapPlanTemplates=Ruins',
                  f'-ERMapPlanTeamSize={args.team_size}', '-ERMapPlanVerifySeeds=512',
                  f'-ERMapPhysicsSeeds={args.seed},73,7919',
                  '-ExecCmds=Automation RunTests EclipseRecoil.Maps.TeamSizing+EclipseRecoil.Maps.Interiors+EclipseRecoil.Destruction.SharedMapThemes',
                  '-TestExit=Automation Test Queue Empty'],
        cwd=root, stdout=handle, stderr=subprocess.STDOUT, timeout=1200,
    )
lines = log.read_text(errors='replace').splitlines()
for line in lines:
    if 'LogAutomationController: Error:' in line or 'Result={' in line or 'ER_MAP_SIZING_VERIFIED' in line:
        print(line)
print('Log', log)
success = {name for line in lines for name in re.findall(r'Result=\{Success\} Name=\{(\w+)\}', line)}
raise SystemExit(0 if result.returncode == 0 and {'TeamSizing', 'TeamSizingPhysics', 'Interiors', 'SharedMapThemes'} <= success else 1)
