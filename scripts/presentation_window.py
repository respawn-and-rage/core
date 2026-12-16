"""Bring a Metal test window to the front after Unreal creates its viewport."""
import subprocess
import time


def activate_client(client, log):
    # LaunchServices can leave a directly launched editor behind other windows.
    deadline=time.monotonic()+45
    while 'ER_PRESENT id=' not in log.read_text(errors='replace'):
        if client.poll() is not None or time.monotonic()>deadline:raise RuntimeError('No Metal client')
        time.sleep(.2)
    subprocess.run(['swift','-e',f'import AppKit; NSRunningApplication(processIdentifier: {client.pid})?.activate(options: [.activateAllWindows])'],check=True,timeout=20)
