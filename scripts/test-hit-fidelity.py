#!/usr/bin/env python3
"""Compare the visible figure with server hit bodies, floor contact, and shot timing."""
from pathlib import Path
import argparse
import math
import os
import re
import statistics
import subprocess
import time
from client_shutdown import settle_clients

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--lag',type=int,nargs='*',help='One-way PktLag values in ms: run two peers instead of geometry')
parser.add_argument('--zones',action='store_true',help='Audit head/neck agreement and export four silhouette views per pose')
parser.add_argument('--map',default='L_Depot')
parser.add_argument('--jitter',type=int,default=0,help='Packet lag variance in ms on both peers')
parser.add_argument('--loss',type=int,default=0,help='Outgoing packet loss percent on both peers')
parser.add_argument('--client-fps',type=int,default=60,help='Remote client frame cap for slow-client checks')
parser.add_argument('--fire-input',action='store_true',help='Verify predicted feedback, automatic release and same-frame taps over saved moves')
parser.add_argument('--tracer-strafe',action='store_true',help='Render and audit the remote shooter firing a burst while strafing')
parser.add_argument('--presentation',action='store_true',help='Use a visible Metal client and audit the server view against presented frames')
parser.add_argument('--visible-target',action='store_true',help='Track a running character in an unobstructed lane with the Metal client')
args=parser.parse_args()
if args.zones and (args.lag is not None or args.fire_input or args.tracer_strafe):
    parser.error('--zones requires the geometry probe')
if args.visible_target:args.presentation=True
if args.presentation and (args.fire_input or args.tracer_strafe or not args.lag):
    parser.error('--presentation needs --lag with one or more delays and the tracking probe')
if args.tracer_strafe:args.fire_input=True
if args.jitter<0 or not 0<=args.loss<=100 or args.client_fps<1:parser.error('jitter >= 0, loss 0..100 and client-fps >= 1 are required')
if args.fire_input and args.lag is None:args.lag=[0]
project=Path(__file__).resolve().parents[1]
engine=Path(os.environ.get('UE_ROOT','/Users/Shared/Epic Games/UE_5.8'))
editor=engine/'Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor'
logs=project/'Saved/Testing';logs.mkdir(parents=True,exist_ok=True)
base=[str(editor),str(project/'RespawnAndRage.uproject'),'-game','-nullrhi','-nosound','-unattended','-NoSplash','-Multiprocess','-stdout','-FullStdOutLogOutput','-ExecCmds=t.MaxFPS 60']
travel=f'/Game/EclipseRecoil/Maps/{args.map}?ERFullArsenalTest?ERAlphaBots=0?EROmegaBots=0'
fields=lambda line:dict(re.findall(r'(\w+)=([^ ]+)',line))

def number(row,key):return float(row[key])
def spread(values):return f'{min(values):.2f}..{max(values):.2f} mean {statistics.fmean(values):.2f}'

def compare_scene(clientlog,hostlog,shots,rewound):
    def records(path,tag):
        rows={}
        for line in path.read_text(errors='replace').splitlines():
            if tag in line:
                row=fields(line)
                rows[int(row['shot'])]=row
        return rows
    def point(row,key):
        return tuple(map(float,row[key].split(',')))
    visible=records(clientlog,'ER_PRESENTED_HEAD ')
    history=records(hostlog,'ER_SCENE_PAIR ')
    ids=sorted(visible.keys() & history.keys() & shots.keys() & rewound.keys())
    if len(ids)<10 or len(ids)<.9*len(shots):
        raise RuntimeError(f'Only {len(ids)}/{len(shots)} paired pose samples')
    shifts=[float(history[i]['delta_ms']) for i in ids]
    print(f'Paired {len(ids)}/{len(shots)}, adjusted {sum(t!=0 for t in shifts)}, clock_ms {spread(shifts)}')
    for label,actual,before,after in [
            ('head_xyz',lambda i:point(visible[i],'xyz'),lambda i:point(history[i],'prev'),lambda i:point(history[i],'head')),
            ('spine_xy',lambda i:shots[i]['target'],lambda i:point(history[i],'spine'),lambda i:rewound[i]['target'])]:
        for name,predicted in [('receipt',before),('scene',after)]:
            errors=[math.dist(actual(i),predicted(i)) for i in ids]
            p95=sorted(errors)[math.ceil(.95*len(errors))-1]
            print(f'{label} {name} cm: {spread(errors)} median {statistics.median(errors):.2f} p95 {p95:.2f}')

    # Project onto the horizontal camera-right axis. This excludes depth
    # differences that barely move a distant figure across the reticle.
    for name,key in [('receipt','prev'),('scene','head')]:
        lateral=[]
        for i in ids:
            x,y,_=point(visible[i],'xyz')
            u,v,_=point(history[i],key)
            yaw=math.radians(shots[i]['yaw'])
            lateral.append(abs((y-v)*math.cos(yaw)-(x-u)*math.sin(yaw)))
        print(f'head_lateral {name} cm: {spread(lateral)} median {statistics.median(lateral):.2f}')

def geometry():
    prefix='hit-zones' if args.zones else 'hit-fidelity'
    path=logs/f'{prefix}-{args.map}.log'
    extra=['-ERHitZones'] if args.zones else []
    with path.open('w') as out:
        code=subprocess.run(base+[travel+'?Name=Fidelity','-ERHitFidelityProbe']+extra,stdout=out,stderr=subprocess.STDOUT,timeout=420).returncode
    text=path.read_text(errors='replace').splitlines()
    pose=[fields(l) for l in text if 'ER_HIT_FIDELITY_POSE' in l]
    view=[fields(l) for l in text if 'ER_HIT_FIDELITY_VIEW' in l]
    complete=any('ER_HIT_FIDELITY_COMPLETE' in l for l in text) and any('ER_HIT_HISTORY_QUERY result=PASS' in l for l in text)
    print(f'ER_HIT_FIDELITY_RUN exit={code} complete={int(complete)} poses={len(pose)} views={len(view)}')
    for name,keep in [('stand knife',lambda r:r['posture']=='stand' and r['slot']=='0' and r['moving']=='0'),
                      ('stand rifle',lambda r:r['posture']=='stand' and r['slot']!='0' and r['moving']=='0'),
                      ('crouch rifle',lambda r:r['posture']=='crouch' and r['slot']!='0'),
                      ('prone',lambda r:r['posture']=='prone'),
                      ('running rifle',lambda r:r['moving']=='1')]:
        rows=[r for r in pose if keep(r)];cells=[r for r in view if keep(r)]
        if not rows or not cells:continue
        print(f'{name}: body_cm {spread([number(r,"body_max_cm") for r in rows])}  body_deg {spread([number(r,"body_max_deg") for r in rows])}')
        print(f'  capsule_gap {spread([number(r,"capsule_gap") for r in rows])}  sole_gap {spread([number(r,"sole_gap") for r in rows])}')
        print(f'  missed% {spread([number(r,"missed_pct") for r in cells])}  phantom% {spread([number(r,"phantom_pct") for r in cells])}')
        print(f'  margin3 missed {spread([number(r,"margin3_missed") for r in cells])} phantom {spread([number(r,"margin3_phantom") for r in cells])}  margin5 missed {spread([number(r,"margin5_missed") for r in cells])} phantom {spread([number(r,"margin5_phantom") for r in cells])}')
        print(f'  deep_miss% {spread([number(r,"deep_miss_pct") for r in cells])}  deep_phantom% {spread([number(r,"deep_phantom_pct") for r in cells])}  feet_missed% {spread([number(r,"feet_missed_pct") for r in cells])}')
    if args.zones and complete:
        from hit_zones import report
        report(logs,pose,view)
    # Bodies must follow the rendered bones in every state; soles touch flat floors when still.
    bodies=bool(pose) and all(number(r,'body_max_cm')<1 for r in pose)
    soles=bool(pose) and all(number(r,'sole_gap')>=-1 if r['posture']=='prone' else abs(number(r,'sole_gap'))<1 for r in pose if r['moving']=='0')
    running=[r for r in pose if r['moving']=='1' and r['posture']=='stand' and number(r,'speed')>=50]
    running_clear=bool(running) and all(number(r,'sole_gap')>=-.2 for r in running)
    print(f'ER_HIT_FIDELITY_RESULT bodies={int(bodies)} soles={int(soles)} running_clear={int(running_clear)}')
    raise SystemExit(0 if code==0 and complete and bodies and soles and running_clear else 1)

def lag(ms):
    suffix=f'-j{args.jitter}-l{args.loss}-fps{args.client_fps}' if args.jitter or args.loss or args.client_fps!=60 else ''
    if args.presentation:suffix+='-presented'
    if args.visible_target:suffix+='-lane'
    if args.fire_input:suffix+='-fire'
    if args.tracer_strafe:suffix+='-tracer'
    hostlog=logs/f'hit-lag-{ms}{suffix}-host.log';clientlog=logs/f'hit-lag-{ms}{suffix}-client.log'
    emulation=[f'-PktLag={ms}',f'-PktLagVariance={args.jitter}',f'-PktLoss={args.loss}']
    if args.visible_target:emulation+=['-ERVisibleTarget']
    if args.fire_input:emulation+=['-ERFireInputProbe']
    processes=[];handles=[]
    try:
        handles.append(hostlog.open('w'))
        host=subprocess.Popen(base+[travel+'?listen?Name=Target','-port=17971','-ERHitLagProbe']+emulation,stdout=handles[-1],stderr=subprocess.STDOUT)
        processes.append(host);deadline=time.monotonic()+90
        while 'listening on port 17971' not in hostlog.read_text(errors='replace'):
            if host.poll() is not None or time.monotonic()>deadline:raise RuntimeError('Lag host did not listen')
            time.sleep(.2)
        handles.append(clientlog.open('w'))
        clientbase=[arg for arg in base if not arg.startswith('-ExecCmds=')]+[f'-ExecCmds=t.MaxFPS {args.client_fps}']
        if args.presentation:
            clientbase.remove('-nullrhi')
            clientbase.remove('-unattended')
            clientbase+=['-windowed','-WinX=160','-WinY=150','-ResX=1280','-ResY=720','-ERLabTiming']
        if args.tracer_strafe:
            clientbase.remove('-nullrhi')
            clientbase+=['-windowed','-ResX=1280','-ResY=720','-ERTracerStrafe','-ERTracerAudit']
            (logs/'Tracer-Strafe.png').unlink(missing_ok=True)
        client=subprocess.Popen(clientbase+['127.0.0.1:17971?Name=Shooter','-ERHitLagProbe']+emulation,stdout=handles[-1],stderr=subprocess.STDOUT)
        processes.append(client)
        if args.presentation:
            from presentation_window import activate_client
            activate_client(client,clientlog)
        host.wait(timeout=120)
    finally:
        settle_clients(processes,handles)
        for process in processes:
            if process.poll() is None:
                process.terminate()
                try:process.wait(timeout=5)
                except subprocess.TimeoutExpired:process.kill();process.wait()
        for handle in handles:handle.close()
    if args.fire_input:
        report=clientlog.read_text(errors='replace')
        for line in report.splitlines():
            if 'ER_FIRE_INPUT_' in line:print(line)
        if host.returncode!=0 or 'ER_FIRE_INPUT_COMPLETE result=PASS' not in report or 'ER_FIRE_INPUT_FAIL' in report:
            raise RuntimeError(f'Fire input transport failed; inspect {hostlog} and {clientlog}')
        if args.tracer_strafe:
            predicted=[fields(line) for line in report.splitlines() if 'ER_TRACER_PREDICT ' in line]
            confirmations=[fields(line) for line in report.splitlines() if 'ER_TRACER_CONFIRM ' in line]
            confirmed={row['key']:row for row in confirmations}
            moving=[row for row in predicted if row['flash']=='1' and float(row['speed'])>=100]
            paired=[row for row in moving if row['key'] in confirmed and
                    int(confirmed[row['key']]['frame'])>int(row['frame']) and
                    float(confirmed[row['key']]['muzzle_shift'])>5]
            print(f'ER_TRACER_STRAFE moving_predictions={len(moving)} confirmed_after_movement={len(paired)}')
            if len(paired)<2 or not (logs/'Tracer-Strafe.png').is_file():
                raise RuntimeError(f'Tracer strafe audit failed; inspect {clientlog}')
        return
    def read(path,tag):
        rows={}
        for line in path.read_text(errors='replace').splitlines():
            match=re.search(tag+r' shot=(\d+) target=V\(X=([-\d.]+), Y=([-\d.]+), Z=[-\d.]+\) yaw=([-\d.]+)',line)
            if match:rows[int(match[1])]=dict(target=(float(match[2]),float(match[3])),yaw=float(match[4]))
        return rows
    server=read(hostlog,'ER_HIT_LAG_SERVER');rewound=read(hostlog,'ER_HIT_LAG_REWOUND');shots=read(clientlog,'ER_HIT_LAG_CLIENT')
    gaps=[];yaws=[]
    for shot,row in shots.items():
        if shot not in server:continue
        gaps.append(math.dist(row['target'],server[shot]['target']))
        yaws.append(abs((row['yaw']-server[shot]['yaw']+180)%360-180))
    compensated=[math.dist(row['target'],rewound[shot]['target']) for shot,row in shots.items() if shot in rewound]
    print(f'compensated target_offset_cm {spread(compensated) if compensated else "none"}')
    if args.presentation and not shots:raise RuntimeError('No presented views sampled. Keep the client visible and the screen unlocked.')
    if not gaps or len(compensated)!=len(gaps):raise RuntimeError('Missing shot samples')
    if args.presentation:
        compare_scene(clientlog,hostlog,shots,rewound)
        accepted=[fields(line) for line in hostlog.read_text(errors='replace').splitlines() if 'ER_ACCEPTED_FRAME ' in line]
        print(f'Presented moves resolved {len(accepted)}/{len(gaps)}')
        if len(accepted)<10 or len(accepted)<.9*len(gaps) or any(not 0<=float(row['age_ms'])<=200 for row in accepted):
            raise RuntimeError('Insufficient validated presentation references or excessive history age')
    if ms>0 and statistics.fmean(compensated)>=statistics.fmean(gaps):raise RuntimeError('Rewind did not reduce mean target error')
    exact=sum(error<.5 for error in yaws)
    if args.presentation and exact<.9*len(yaws):
        raise RuntimeError(f'Only {exact}/{len(yaws)} shots matched displayed yaw within 0.5 degrees')
    tracking='visible lane' if args.visible_target else '120 deg/s'
    print(f'lag one-way={ms}ms shots={len(gaps)}: target_offset_cm {spread(gaps) if gaps else "none"}  aim_exact {exact}/{len(yaws)}  aim_yaw_error_deg {spread(yaws) if yaws else "none"} at {tracking}')

if args.lag is None:geometry()
else:
    for ms in args.lag:lag(ms)
