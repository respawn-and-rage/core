#!/usr/bin/env python3
"""Run Rocky layout and physical collision automation in the Unreal Editor."""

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
mode.add_argument('--render', action='store_true', help='Capture the arena, tunnel, trail and summit in Metal')
parser.add_argument('--seed', type=int, default=42)
parser.add_argument('--team-size', type=int, choices=range(1, 17), default=2)
parser.add_argument('--port', type=int, default=17989)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
editor = (Path(os.environ.get('UE_ROOT', '/Users/Shared/Epic Games/UE_5.8'))
          / 'Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor')
out = root / 'Saved/Testing'
out.mkdir(parents=True, exist_ok=True)
common = [str(editor), str(root / 'RespawnAndRage.uproject'), '-nosound',
          '-unattended', '-NoSplash', '-Multiprocess', '-stdout', '-FullStdOutLogOutput']


if args.game or args.network or args.render:
    raise SystemExit(0 if run_game("Rocky", ("Overview", "Tunnel", "Trail", "Summit"), args, root, out, common) else 1)

log = out / 'rocky-automation.log'
with log.open('w') as handle:
    result = subprocess.run(
        common + ['/Engine/Maps/Entry', '-nullrhi', '-ExecCmds=Automation RunTests EclipseRecoil.Maps.Rocky',
         '-TestExit=Automation Test Queue Empty'],
        cwd=root, stdout=handle, stderr=subprocess.STDOUT, timeout=1800,
    )
lines = log.read_text(errors='replace').splitlines()
for line in lines:
    if 'LogAutomationController: Error:' in line or any(token in line for token in
            ('Result={', 'ER_ROCKY_LAYOUT', 'ER_ROCKY_PHYSICS', 'ER_MAP_BUILD_EXHAUSTED', 'ER_MAP_COLLISION_REJECT')):
        print(line)
print('Log', log)
success = {name for line in lines for name in re.findall(r'Result=\{Success\} Name=\{(\w+)\}', line)}
raise SystemExit(0 if result.returncode == 0 and success == {'Layout', 'Physics', 'RockClimb'} else 1)
