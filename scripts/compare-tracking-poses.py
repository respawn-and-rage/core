#!/usr/bin/env python3
"""Replay the constant-velocity clock on the same recorded lateral runs."""
import argparse
from bisect import bisect_left
import csv
import math
from pathlib import Path
import re
import statistics

def samples(path, tag, key='shot'):
    rows = {}
    with path.open(errors='replace') as stream:
        for line in stream:
            if tag+' ' in line:
                row = dict(re.findall(r'(\w+)=(\S+)', line))
                rows[int(row[key]) if key!='time' else float(row[key])] = row
    return rows

def vector(row, key):
    return tuple(map(float,row[key].split(',')))

def check_braking(frames):
    # Independent lane check after posture and smoothing have both run.
    stamp = velocity = acceleration = 0.
    errors = []
    for row in frames.values():
        speed = float(row['vel'])
        time = float(row['stamp'])
        if time!=stamp:
            dt = time-stamp
            acceleration = (speed-velocity)*math.copysign(1,speed)/dt if stamp and .001<dt<=.2 else 0.
            stamp,velocity = time,speed
        if abs(float(row.get('brake',0)))<.03 or acceleration>=-800:
            continue
        stop = float(row['pos'])+speed*abs(speed)/(2*min(3500,-acceleration))
        errors.append(abs(vector(row,'root')[1]-stop))
    if errors:
        print(f'Braking frames {len(errors)} max stop error {max(errors):.3f} cm')
        if max(errors)>.1:
            raise ValueError('Final mesh differs from stop. Do not use this braking baseline.')

def compare(host):
    client = host.with_name(host.name.replace('-host.log','-client.log'))
    pairs = samples(host,'ER_SCENE_PAIR')
    brackets = samples(host,'ER_FRAME_BRACKET')
    # A missing movement reference keeps the receipt estimate in both modes.
    accepted = {}
    resolved = False
    with host.open(errors='replace') as stream:
        for line in stream:
            if 'ER_ACCEPTED_FRAME ' in line:
                resolved = True
                age = float(re.search(r'age_ms=([0-9.]+)',line)[1])/1000
            if 'ER_SCENE_PAIR ' in line and resolved:
                accepted[int(re.search(r'shot=(\d+)',line)[1])] = age
            if 'ER_HIT_LAG_SERVER ' in line:
                resolved = False
    history = samples(host,'ER_AUTH_POSE','time')
    times = sorted(history)
    frames = samples(client,'ER_PROXY_POSE','frame')
    check_braking(frames)
    visible = samples(client,'ER_PRESENTED_HEAD')
    shots = samples(client,'ER_HIT_LAG_CLIENT')
    if not times or not frames or not pairs:
        raise ValueError(f'Missing visible lane diagnostics in {host}')

    def interpolate(t,key):
        index = bisect_left(times,t)
        if index==0 or index==len(times):
            return vector(history[times[max(0,index-1)]],key)
        left,right = times[index-1:index+1]
        alpha = (t-left)/(right-left)
        return tuple(a+(b-a)*alpha for a,b in zip(vector(history[left],key),vector(history[right],key)))

    for shot in sorted(pairs.keys() & visible.keys() & shots.keys()):
        pair = pairs[shot]
        frame = int(visible[shot]['frame'])
        proxy = frames[frame]
        root = vector(proxy,'root')
        head = vector(visible[shot],'xyz')
        velocity = float(proxy['vel'])
        stamp = float(proxy['stamp'])
        now,estimate,query = (float(pair[k]) for k in ('now','estimate','query'))
        # This lane moves only along Y. Reproduce the prior 100 cm/s cutoff,
        # 100 ms projection gate and the same server-side validation limits.
        brake = float(proxy.get('brake',0))
        raw_head = (head[0],head[1]-brake,head[2])
        prior = estimate
        if shot in accepted and shot not in brackets and stamp>0 and abs(velocity)>100:
            shift = (root[1]-brake-float(proxy['pos']))/velocity
            candidate = stamp+shift
            if abs(shift)<=.1 and 0<=now-candidate<=.2:
                prior = min(estimate+.05,max(estimate-.05,candidate))
        yaw = math.radians(float(shots[shot]['yaw']))
        def lateral(a,b):
            return (a[1]-b[1])*math.cos(yaw)-(a[0]-b[0])*math.sin(yaw)
        actual = vector(pair,'head')
        reference = interpolate(prior,'head')
        movement = lateral(root,interpolate(query,'root'))
        total = lateral(head,actual)
        previous = frames.get(frame-1,proxy)
        previous_stamp = float(previous['stamp'])
        gap = (stamp-previous_stamp)*1000 if stamp>0 and previous_stamp>0 else 0
        # On an unchanged velocity segment the only change in projected
        # time from linear motion is the upper-body cue. Keep the same
        # receipt limit in both samples to isolate its contribution.
        without_pose = None
        if (shot in accepted and abs(velocity)>=200 and float(previous['vel'])==velocity
                and 0<gap<=200 and float(proxy['scene'])>0):
            linear = stamp+min(.16,max(-.1,(root[1]-float(proxy['pos']))/velocity))
            latest = max(estimate+.05,now-accepted[shot])
            if 0<=accepted[shot]<=.2 and -1/30<=now-linear<=.2+1/15:
                linear = min(now,max(now-.2,linear))
            t = min(latest,max(estimate-.05,linear)) if 0<=now-linear<=.2000001 else estimate
            without_pose = abs(lateral(head,interpolate(t,'head')))
        yield dict(run=host.stem,shot=shot,frame_ms=float(shots[shot]['dt'])*1000,
                   accepted=int(shot in accepted),bracket=int(shot in brackets),turn=int(abs(root[1])>=275),sample_gap_ms=gap,
                   repeated=int(stamp>0 and stamp==float(previous['stamp'])),
                   brake_cm=brake,age_ms=(now-float(proxy['scene']))*1000 if float(proxy['scene'])>0 else None,
                   before_lateral_cm=abs(lateral(raw_head,reference)),after_lateral_cm=abs(total),
                   before_xyz_cm=math.dist(raw_head,reference),after_xyz_cm=math.dist(head,actual),
                   steady_without_pose_cm=without_pose,motion_signed_cm=movement,pose_signed_cm=total-movement,
                   history_check_cm=math.dist(actual,interpolate(query,'head')))

def report(label,rows):
    if not rows:return
    print(label,len(rows),'interpolated',sum(r['bracket'] for r in rows))
    for k in ('before_lateral_cm','after_lateral_cm','before_xyz_cm','after_xyz_cm'):
        errors=sorted(row[k] for row in rows)
        print(f'{k} mean {statistics.mean(errors):.2f} median {statistics.median(errors):.2f} p95 {errors[math.ceil(.95*len(errors))-1]:.2f} max {max(errors):.2f} over10 {sum(e>10 for e in errors)}')
    steady=[r for r in rows if r['steady_without_pose_cm'] is not None]
    if steady:
        print('steady speed n=%d without pose %.2f with pose %.2f' %
              (len(steady),statistics.mean(r['steady_without_pose_cm'] for r in steady),
               statistics.mean(r['after_lateral_cm'] for r in steady)))
    print('motion MAE %.2f pose MAE %.2f replay check max %.3f' %
          (statistics.mean(abs(r['motion_signed_cm']) for r in rows),
           statistics.mean(abs(r['pose_signed_cm']) for r in rows),
           max(r['history_check_cm'] for r in rows)))

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('hosts',type=Path,nargs='+')
    parser.add_argument('--csv',type=Path)
    args=parser.parse_args()
    all_rows=[]
    for host in args.hosts:
        group=list(compare(host))
        report(host.name,group)
        all_rows.extend(group)
    report('All',all_rows)
    report('Turn zone', [r for r in all_rows if r['turn']])
    report('Repeated or gap >100 ms', [r for r in all_rows if r['repeated'] or r['sample_gap_ms']>100])
    if args.csv and all_rows:
        with args.csv.open('w',newline='') as stream:
            writer=csv.DictWriter(stream,fieldnames=all_rows[0].keys())
            writer.writeheader()
            writer.writerows(all_rows)
