#!/usr/bin/env python3
"""Exercise City, Little Town, Ramelle and Turnpike with Unreal Editor."""

import argparse
import os
from pathlib import Path
import re
import subprocess

from outdoor_probe import run_game

maps = ('City', 'LittleTown', 'Ramelle', 'Turnpike')
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--templates', nargs='+', choices=maps, default=maps)
parser.add_argument('--team-size', type=int, choices=range(1, 17), default=2)
parser.add_argument('--seed', type=int, default=42)
parser.add_argument('--port', type=int, default=17987)
mode = parser.add_mutually_exclusive_group()
mode.add_argument('--game', action='store_true', help='Walk through a building, break glass and regenerate')
mode.add_argument('--network', action='store_true', help='Check initial and late loopback clients')
mode.add_argument('--render', action='store_true', help='Capture the district, entrances, hatches, upper routes and plan in Metal')
mode.add_argument('--physics', action='store_true', help='Only run the physical route checks')
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
out = root / 'Saved/Testing'
out.mkdir(parents=True, exist_ok=True)
editor = (Path(os.environ.get('UE_ROOT', '/Users/Shared/Epic Games/UE_5.9'))
          / 'Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor')
common = [str(editor), str(root / 'RespawnAndRage.uproject'), '-nosound', '-unattended',
          '-NoSplash', '-Multiprocess', '-stdout', '-FullStdOutLogOutput']

if args.game or args.network or args.render:
    views = ('Overview', 'Entrance', 'Hatch', 'High', 'Plan')
    results = [run_game(name, views + ('Belfry', 'Quay') if name == 'Ramelle' else views, args, root, out, common)
               for name in args.templates]
    raise SystemExit(0 if all(results) else 1)

tests = 'EclipseRecoil.Maps.TeamSizingPhysics'
expected = {'TeamSizingPhysics'}
if not args.physics:
    tests = ('EclipseRecoil.Maps.TeamSizing+EclipseRecoil.Maps.DensityBudgets+'
             'EclipseRecoil.Maps.Interiors+EclipseRecoil.Destruction.SharedMapThemes')
    expected.update(('TeamSizing', 'DensityBudgets', 'Interiors', 'SharedMapThemes'))
log = out / f'urban-{"physics" if args.physics else "automation"}-{args.team_size}v{args.team_size}.log'
with log.open('w') as stream:
    run = subprocess.run(
        common + ['/Engine/Maps/Entry', '-nullrhi', '-LogCmds=LogSkinnedMeshComp Error', '-ERMapPlanTemplates=' + ','.join(args.templates),
                  f'-ERMapPlanTeamSize={args.team_size}', '-ERMapPlanVerifySeeds=512',
                  f'-ERMapPlanSeeds={args.seed},73,7919', f'-ERMapPhysicsSeeds={args.seed},73,7919',
                  '-ExecCmds=Automation RunTests ' + tests, '-TestExit=Automation Test Queue Empty'],
        cwd=root, stdout=stream, stderr=subprocess.STDOUT, timeout=1800,
    )
text = log.read_text(errors='replace')
for line in text.splitlines():
    if any(key in line for key in ('LogAutomationController: Error:', 'Result={', 'ER_MAP_SIZING_VERIFIED')):
        print(line)
print('Log', log)
success = set(re.findall(r'Result=\{Success\} Name=\{(\w+)\}', text))
raise SystemExit(0 if run.returncode == 0 and expected <= success and 'Result={Fail}' not in text else 1)
