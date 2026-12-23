#!/usr/bin/env python3
"""Real LAN discovery or direct join, strict-majority lobby and seamless travel tests."""
from pathlib import Path
import argparse
import os
import subprocess
import re
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--fire-training', action='store_true', help='Verify the indoor hall ballot and travel')
parser.add_argument('--industrial', action='store_true', help='Vote for the generated Central Building instead of Middle Eastern Alleys')
parser.add_argument('--village', action='store_true', help='Vote for Village and verify its generated geometry on every peer')
parser.add_argument('--ruins', action='store_true', help='Vote for Ruins and verify its generated geometry on every peer')
parser.add_argument('--rocky', action='store_true', help='Vote for Rocky and verify its generated geometry on every peer')
parser.add_argument('--map-sizing', action='store_true', help='Roster-based sizing, odd-player rounding and travel descriptor')
parser.add_argument('--skull-hunt', action='store_true', help='Verify the mode vote and Skull Hunt scoring over LAN')
parser.add_argument('--browser', action='store_true', help='Join the LAN host from Play Online during and after Internet search')
parser.add_argument('--direct', action='store_true', help='Join via hostname and IPv4 on a custom port instead of LAN discovery')
parser.add_argument('--timeout', action='store_true', help='Also check the real 30-second no-server timeout')
parser.add_argument('--settings', action='store_true', help='Check fullscreen defaults and preferences across two graphical launches')
parser.add_argument('--focus', action='store_true', help='Graphical foreground fullscreen/menu/game mouse capture recovery probe')
parser.add_argument('--ballot-gallery', action='store_true', help='Capture the first and final Skull Hunt ballots on the host')
parser.add_argument('--gallery', action='store_true', help='Capture the menu pages using Metal')
args = parser.parse_args()
if args.browser and args.direct:
    parser.error('Choose either --browser or --direct')
if args.ballot_gallery:
    args.skull_hunt = True
if sum((args.fire_training, args.industrial, args.village, args.rocky, args.ruins)) > 1:
    parser.error('Choose at most one map for the lobby test')
voted_map = 3 if args.fire_training else 7 if args.ruins else 6 if args.rocky else 4 if args.village else 0 if args.industrial else 2
root = Path(__file__).resolve().parents[1]
exe = Path(os.environ.get('UE_ROOT', '/Users/Shared/Epic Games/UE_5.9')) / 'Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor'
out = root / 'Saved/Testing' / ('SkullHunt' if args.skull_hunt else 'LobbyDirect' if args.direct else 'Lobby')
out.mkdir(parents=True, exist_ok=True)
os.environ.setdefault('RR_MATCH_STATS_DIR', str(out / 'MatchStats'))
common = [str(exe), str(root / 'RespawnAndRage.uproject'), '-game', '-nosound', '-unattended', '-NoSplash', '-Multiprocess', '-stdout', '-FullStdOutLogOutput', '-ExecCmds=t.MaxFPS 60,sg.GlobalIlluminationQuality 0,sg.ReflectionQuality 0,sg.ShadowQuality 1']
if args.map_sizing:
    common.append('-ERMapSizingLobbyTest')
if args.skull_hunt:
    common.append('-ERSkullHuntProbe')
common.append(f'-ERLobbyProbeMap={voted_map}')
children, handles = [], []

def launch(role, extra, user=None):
    handle = (out / (role + '.log')).open('w')
    handles.append(handle)
    command = common + ['/Game/EclipseRecoil/Maps/L_MainMenu', '-UserDir=' + str(out / ('user-' + (user or role)))] + extra
    if role == 'focus':
        # A shell-launched binary can start on an inactive macOS Space.
        # Use Launch Services for this foreground test, as for a Finder launch.
        command = ['/usr/bin/open', '-n', '-W', '--stdout', handle.name,
                   '-a', str(exe.parents[2]), '--args', *command[1:], '-Seconds=45']
    process = subprocess.Popen(command, stdout=handle, stderr=subprocess.STDOUT)
    children.append(process)
    return process

def log(role):
    return (out / (role + '.log')).read_text(errors='replace')

def wait_for(role, process, marker, timeout=75):
    end = time.monotonic() + timeout
    while marker not in log(role):
        if 'ER_LOBBY_PROBE_COMPLETE result=FAIL' in log(role):
            raise RuntimeError(f'{role}: probe failed; inspect {out / (role + ".log")}')
        if process.poll() is not None or time.monotonic() > end:
            raise RuntimeError(f'{role}: missing {marker}; inspect {out / (role + ".log")}')
        time.sleep(.2)

try:
    if args.focus:
        # Foreground activation is part of this test; unattended/multiprocess
        # launches deliberately suppress it on macOS.
        common.remove('-unattended')
        common.remove('-Multiprocess')
        user = 'focus-' + str(time.time_ns())
        process = launch('focus', ['-ERWindowInputProbe'], user=user)
        process.wait(timeout=90)
        output = log('focus')
        print('\n'.join(line for line in output.splitlines() if 'ER_LOBBY_' in line or 'ER_WINDOW_INPUT' in line), flush=True)
        assert process.returncode == 0 and 'ER_WINDOW_INPUT_COMPLETE result=PASS' in output
    elif args.settings:
        # Fresh isolated user settings ensure the default is actually tested.
        import shutil
        shutil.rmtree(out / 'user-settings', ignore_errors=True)
        for mode in ('write', 'read'):
            process = launch('settings-' + mode, ['-MultiprocessSaveConfig', '-ERSettings' + mode.title()], user='settings')
            process.wait(timeout=90)
            assert process.returncode == 0 and 'ER_SETTINGS_COMPLETE ' + mode + ' result=PASS' in log('settings-' + mode)
            profile = out / 'user-settings/Saved/Config/MacEditor/GameUserSettings.ini'
            saved = profile.read_bytes()
            assert b'MouseSensitivity=' in saved and b'MouseAcceleration=' not in saved
            if mode == 'write':
                # Simulate upgrading an existing profile before the second launch.
                section = b'[EclipseRecoil.Input]'
                assert section in saved
                profile.write_bytes(saved.replace(section, section + b'\nMouseAcceleration=1', 1))
            print('\n'.join(line for line in log('settings-' + mode).splitlines() if 'ER_LOBBY_' in line or 'ER_SETTINGS_' in line), flush=True)
        print('Settings across restarts: PASS', flush=True)
    elif args.gallery:
        gallery = launch('gallery', ['-ERMenuGallery', '-windowed', '-ResX=1280', '-ResY=720', '-port=17949', '-ERDiscoveryPort=17950'])
        gallery.wait(timeout=150)
        assert gallery.returncode == 0 and 'ER_MENU_GALLERY_COMPLETE result=PASS' in log('gallery')
        print('Metal menu gallery:', out / 'user-gallery/Saved/Screenshots/Menu')
    else:
        ports = ['-port=17941', '-ERDiscoveryPort=17942']
        ports += (['-RenderOffscreen', '-windowed', '-ResX=1280', '-ResY=720', '-ERBallotCapture=' + str(out)]
                  if args.ballot_gallery else ['-nullrhi'])
        host = launch('host', ports + ['-ERLobbyProbeHost'])
        wait_for('host', host, 'ER_LAN_BEACON bound=0.0.0.0:17942')
        sockets = subprocess.check_output(['/usr/sbin/lsof', '-nP', '-a', '-p', str(host.pid), '-iUDP'], text=True)
        assert '*:17941' in sockets and '*:17942' in sockets, sockets
        print('Server game/discovery sockets bound to 0.0.0.0', flush=True)
        join_options = ['-ERLobbyProbeDirectPort=17941'] if args.direct else []
        if args.browser:
            join_options.append('-ERBrowserJoin')
        clients = [launch('client' + str(i), ['-nullrhi', '-ERDiscoveryPort=17942', '-ERLobbyProbeClient=' + str(i)] + join_options) for i in (1, 2)]
        for role, process in [('host', host), ('client1', clients[0]), ('client2', clients[1])]:
            wait_for(role, process, 'ER_LOBBY_PROBE_COMPLETE result=PASS', 155)
            output = log(role)
            assert 'ER_LOBBY_FAIL' not in output, role
            print('\n'.join(line for line in output.splitlines() if 'ER_LOBBY_' in line or 'ER_LAN_FOUND' in line), flush=True)
        assert 'ER_LOBBY_PASS ready_rpc_blocked_during_lobby_wait' in log('host')
        assert 'ER_LOBBY_PASS ready_rpc_accepted_after_lobby_wait' in log('host')
        assert 'one_of_three_ready_does_not_start' in log('host')
        assert 'ER_LOBBY_START humans=3 ready=2' in log('host')
        for role in ('host', 'client1', 'client2'):
            for check in ('lobby_map_vote_blocked', 'three_generated_previews', 'live_votes_changed_two_to_one'):
                assert f'ER_LOBBY_PASS {check}' in log(role), (role, check)
        assert f'ER_BALLOT_WINNER slot=0 map={voted_map}' in log('host') and 'votes=2 total=3' in log('host')
        winner = re.search(r'ER_BALLOT_WINNER slot=0 map=\d+ seed=(-?\d+)', log('host'))
        assert winner
        for role in ('host', 'client1', 'client2'):
            assert re.search(r'ER_BLOCK_GENERATED template=\S+ rev=\d+ seed=' + winner[1] + r' ', log(role)), role
        joined = 'ER_LOBBY_PASS direct_travel_requested' if args.direct else 'ER_LAN_FOUND'
        assert all(joined in log('client' + str(i)) for i in (1, 2))
        if args.browser:
            assert all('ER_LOBBY_PASS browser_selects_lan' in log('client' + str(i)) for i in (1, 2))
        if args.skull_hunt:
            for process in [*clients, host]:
                assert process.wait(timeout=20) == 0, f'Unreal process {process.pid} failed during shutdown'
        if args.ballot_gallery:
            assert 'ER_LOBBY_PASS graph_returns_to_existing_ballot' in log('host')
            for name in ('FirstVote', 'FinalVote', 'SkullGraph'):
                assert (out / (name + '.png')).is_file()
        if args.timeout:
            timeout = launch('timeout', ['-nullrhi', '-ERDiscoveryPort=17948', '-ERLobbyProbeTimeout'])
            timeout.wait(timeout=65)
            assert timeout.returncode == 0 and 'ER_LOBBY_PASS discovery_timeout_has_actionable_status' in log('timeout')
            print('Real 30-second discovery timeout: PASS', flush=True)
        print(('Direct connection' if args.direct else 'LAN discovery') + ' lobby integration: PASS', flush=True)
finally:
    for process in children:
        if process.poll() is None:
            process.terminate()
    for process in children:
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
    for handle in handles:
        handle.close()
