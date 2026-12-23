#!/usr/bin/env python3
"""Exercise the dedicated lobby's idle exit with an actual loopback client."""
import os
from pathlib import Path
import subprocess
import time

root = Path(__file__).resolve().parents[1]
out = root / 'Saved/Testing/ServerIdle'
out.mkdir(parents=True, exist_ok=True)
editor = Path(os.environ.get('UE_ROOT', '/Users/Shared/Epic Games/UE_5.9')) / 'Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor'
common = [str(editor), str(root / 'RespawnAndRage.uproject'), '-nullrhi', '-nosound', '-unattended',
          '-NoSplash', '-Multiprocess', '-stdout', '-FullStdOutLogOutput', '-ExecCmds=t.MaxFPS 60']
port = '18764'
timeout = 15
env = dict(os.environ, RR_SERVER_IDLE_SECONDS=str(timeout), RR_MATCH_STATS_DIR=str(out / 'MatchStats'))


def launch(role, *args):
    with (out / (role + '.log')).open('w') as log:
        return subprocess.Popen(common + list(args) + ['-UserDir=' + str(out / role)], env=env,
                                stdout=log, stderr=subprocess.STDOUT)


def server_log():
    return (out / 'server.log').read_text(errors='replace')


def wait_for(marker, count=1):
    deadline = time.monotonic() + 60
    while server_log().count(marker) < count:
        if server.poll() is not None or time.monotonic() > deadline:
            raise RuntimeError(f'Missing {marker}, see {out}')
        time.sleep(.1)


def stop(process):
    if process and process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=15)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


client = None
server = launch('server', '-server', '/Game/EclipseRecoil/Maps/L_MainMenu?ERLobby=1',
                '-MULTIHOME=127.0.0.1', '-port=' + port, '-ERDiscoveryPort=18765')
try:
    wait_for('listening on port ' + port)
    wait_for('ER_SERVER_IDLE started')
    client = launch('client', '-game', '127.0.0.1:' + port + '?Name=IdleTest')
    wait_for('Join succeeded:')
    wait_for('ER_SERVER_IDLE cancelled')
    time.sleep(timeout + 1)
    assert client.poll() is None and server.poll() is None and 'ER_SERVER_IDLE shutdown' not in server_log()
    assert 'ER_SERVER_IDLE' not in (out / 'client.log').read_text(errors='replace')
    stop(client)
    wait_for('ER_SERVER_IDLE started', 2)
    assert server.wait(timeout=timeout + 30) == 0
    log = server_log()
    print('\n'.join(line for line in log.splitlines() if 'ER_SERVER_IDLE' in line or 'ER_PLAYER_LEFT' in line))
    assert 'ER_PLAYER_LEFT players=0' in log and log.count('ER_SERVER_IDLE shutdown') == 1
    assert 'ER_ONLINE_QUIT cleaned=1' in log
finally:
    stop(client)
    stop(server)
