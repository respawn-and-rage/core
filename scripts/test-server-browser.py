#!/usr/bin/env python3
"""Open Play Online in Unreal with two delayed loopback beacons and real EOS search."""
import argparse
import os
from pathlib import Path
import re
import socket
import subprocess
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--capture', action='store_true', help='Render the server list with Metal')
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
exe = Path(os.environ.get('UE_ROOT', '/Users/Shared/Epic Games/UE_5.8')) / 'Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor'
out = root / 'Saved/Testing/ServerBrowser'
out.mkdir(parents=True, exist_ok=True)
log = out / 'menu.log'
shot = out / 'PlayOnline.png'
render = ['-RenderOffscreen', '-windowed', '-ResX=1280', '-ResY=720', '-ERBrowserShot=' + str(shot)]
started = time.time()
with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as beacon, log.open('w') as stream:
    beacon.bind(('127.0.0.1', 0))
    beacon.settimeout(.25)
    game = subprocess.Popen([
        str(exe), str(root / 'RespawnAndRage.uproject'), '/Game/EclipseRecoil/Maps/L_MainMenu',
        '-game', '-nosound', '-NoSplash', '-unattended', '-Multiprocess', '-stdout', '-FullStdOutLogOutput',
        '-UserDir=' + str(out / 'user'), '-ERServerBrowserProbe', '-ERDiscoveryPort=' + str(beacon.getsockname()[1]),
        '-ExecCmds=t.MaxFPS 60,sg.GlobalIlluminationQuality 0,sg.ReflectionQuality 0,sg.ShadowQuality 1',
    ] + (render if args.capture else ['-nullrhi']), stdout=stream, stderr=subprocess.STDOUT)
    try:
        version = None
        first = True
        while game.poll() is None and time.time() - started < 130:
            try:
                request, sender = beacon.recvfrom(1024)
            except TimeoutError:
                continue
            if not re.fullmatch(rb'RRLAN2\?[0-9A-Fa-f]{32}', request):
                continue
            if not version:
                match = re.search(rb'ER_BROWSER_VERSION (\S+)', log.read_bytes())
                if not match:
                    continue
                version = match[1]
            prefix = b'RRLAN2!|' + request[7:] + b'|'
            if not first:
                fast = prefix + b'17771|' + version + b'|' + b'1' * 32 + b'|4|16|Bridge'
                beacon.sendto(fast, sender)
                beacon.sendto(fast, sender)
            time.sleep(.16)
            beacon.sendto(prefix + b'17772|' + version + b'|' + b'2' * 32 + b'|6|12|Canal', sender)
            first = False
        assert game.poll() == 0, log
    finally:
        if game.poll() is None:
            game.terminate()
            game.wait(timeout=15)

text = log.read_text(errors='replace')
for line in text.splitlines():
    if 'ER_EOS_PROBE_' in line or 'ER_BROWSER_PROBE' in line or 'ER_ONLINE_SEARCH' in line:
        print(line)
assert 'ER_BROWSER_PROBE result=PASS' in text and 'ER_EOS_PROBE_FAIL' not in text, log
assert 'ER_ONLINE_JOIN connecting' not in text, log
if args.capture:
    assert shot.stat().st_mtime >= started
    print(shot)
