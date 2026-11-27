"""Run an outdoor template probe and verify its initial and late client snapshots."""

import re
import subprocess
import time

from client_shutdown import settle_clients


def run_game(name, views, args, root, out, common):
    marker = "ER_" + name.upper()
    processes, handles = [], []
    paths = {}

    def launch(role, url):
        paths[role] = out / f'{name.lower()}-{role}.log'
        handle = paths[role].open('w')
        handles.append(handle)
        command = common + [url, '-game', f'-ER{name}Probe', f'-port={args.port}',
                            f'-ini:Game:[RespawnAndRage.ServerRules]:Map.ExpectedTeamSize={args.team_size}']
        if args.render:
            command += [f'-ER{name}Gallery','-RenderOffscreen','-windowed','-ResX=1600','-ResY=1000',
                        '-EROutdoorLightingSeed=2','-ExecCmds=t.MaxFPS 60,sg.GlobalIlluminationQuality 0,sg.ReflectionQuality 0']
        else:
            command.append('-nullrhi')
        process = subprocess.Popen(command, cwd=root, stdout=handle, stderr=subprocess.STDOUT)
        processes.append(process)
        return process

    def read(role):
        return paths[role].read_text(errors='replace')

    def wait_phase(phase):
        marker = f'ER_TEMPLATE_STATE phase={phase} '
        deadline = time.monotonic() + 110
        while marker not in read('host'):
            if host.poll() is not None or time.monotonic() >= deadline:
                raise RuntimeError(f'Host did not reach phase {phase}. See {paths["host"]}')
            time.sleep(.2)

    try:
        url = f'/Game/EclipseRecoil/Maps/L_{name}?MapSeed={args.seed}?Name=Host?ERAlphaBots=0?EROmegaBots=0'
        started = time.time()
        host = launch('gallery' if args.render else 'host', url + ('?listen' if args.network else ''))
        if args.network:
            wait_phase(1)
            launch('initial', f'127.0.0.1:{args.port}?Name=Initial')
            wait_phase(2)
            launch('late', f'127.0.0.1:{args.port}?Name=Late')
        host.wait(timeout=180)
        if args.render:
            captures = [out / f'{name}-{view}.png' for view in views]
            return host.returncode == 0 and all(path.is_file() and path.stat().st_mtime >= started for path in captures)
        state = read('host')
        passed = host.returncode == 0 and f'{marker}_GAME result=PASS' in state
        print('\n'.join(line for line in state.splitlines()
                        if 'ER_TEMPLATE_' in line or f'{marker}_GAME' in line))
        if args.network:
            digests = dict(re.findall(r'ER_TEMPLATE_STATE phase=(\d+) digest=(\d+)', state))
            for role, phases in (('initial', ('1', '2', '3')), ('late', ('2', '3'))):
                client = read(role)
                for phase in phases:
                    ready = f'{marker}_PEER_PASS phase={phase} digest={digests.get(phase)}' in client
                    print(role, 'phase', phase, 'PASS' if ready else 'FAIL')
                    passed &= ready
                passed &= 'ER_BLOCK_NET_INCOMPATIBLE' not in client and f'{marker}_PEER_FAIL' not in client
        return passed
    finally:
        settle_clients(processes, handles)
        for process in processes:
            if process.poll() is None:
                process.terminate()
        for process in processes:
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        for handle in handles:
            handle.close()
        print('Logs', *paths.values())
