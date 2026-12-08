#!/usr/bin/env python3
"""Verify the Wall template and its routes in Unreal collision."""

import argparse
import os
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--team-size', type=int, choices=range(1, 17), default=2)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
engine = Path(os.environ.get('UE_ROOT', '/Users/Shared/Epic Games/UE_5.8'))
editor = engine / 'Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor'
logs = root / 'Saved/Testing'
logs.mkdir(parents=True, exist_ok=True)
log = logs / f'wall-{args.team_size}v{args.team_size}-automation.log'
tests = (
    'EclipseRecoil.Maps.TeamSizing+EclipseRecoil.Maps.DensityBudgets+'
    'EclipseRecoil.Maps.Interiors+EclipseRecoil.Destruction.SharedMapThemes'
)
with log.open('w') as handle:
    result = subprocess.run(
        [str(editor), str(root / 'RespawnAndRage.uproject'), '/Engine/Maps/Entry',
         '-nullrhi', '-nosound', '-unattended', '-NoSplash', '-Multiprocess',
         '-stdout', '-FullStdOutLogOutput', '-ERMapPlanTemplates=Wall',
         f'-ERMapPlanTeamSize={args.team_size}', '-ERMapPlanVerifySeeds=512',
         '-ERMapPlanSeeds=42,73,7919', '-ERMapPhysicsSeeds=42,73,7919',
         f'-ExecCmds=Automation RunTests {tests}', '-TestExit=Automation Test Queue Empty'],
        cwd=root, stdout=handle, stderr=subprocess.STDOUT, timeout=1200,
    )
output = log.read_text(errors='replace')
for line in output.splitlines():
    if any(marker in line for marker in ('LogAutomationController: Error:', 'Result={', 'ER_MAP_SIZING_VERIFIED')):
        print(line)
print('Log', log)
success = set(re.findall(r'Result=\{Success\} Name=\{(\w+)\}', output))
expected = {'TeamSizing', 'TeamSizingPhysics', 'DensityBudgets', 'Interiors', 'SharedMapThemes'}
raise SystemExit(0 if result.returncode == 0 and expected <= success else 1)
