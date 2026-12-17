"""Summarise the opt-in ERHitZones orthographic ray grids."""
import csv
from collections import Counter


def measure(grid):
    # Mark the most interior part of the projected head. Erode by one
    # cell in all eight directions until only the last layer remains.
    counts = Counter(''.join(grid))
    head = {(x, y) for y, line in enumerate(grid) for x, c in enumerate(line) if c in '258'}
    hit_head = {(x, y) for y, line in enumerate(grid) for x, c in enumerate(line) if c in '678'}
    center = ''
    if head:
        cx = round(sum(x for x,y in head)/len(head))
        cy = round(sum(y for x,y in head)/len(head))
        if (cx,cy) in head:
            center = {'2':'miss','5':'body','8':'head'}[grid[cy][cx]]
    core = head
    while core:
        inner = {(x, y) for x, y in core if all((x+i, y+j) in core
                 for i in (-1, 0, 1) for j in (-1, 0, 1))}
        if not inner:
            break
        core = inner
    top_gap = 2*(min(y for x,y in hit_head)-min(y for x,y in head)) if head and hit_head else None
    return dict(visible=sum(counts[c] for c in '124578'), missed=counts['1']+counts['2'],
                hits=sum(counts[c] for c in '345678'), outside=counts['3']+counts['6'],
                head=len(head), head_hit=counts['8'], head_other=counts['5'], head_miss=counts['2'],
                center=center, core=len(core), core_hit=len(core & hit_head), top_gap_cm=top_gap,
                head_on_body=counts['7'], head_outside=counts['6'])


def report(logs, poses, views):
    out = logs/'HitZones'
    samples = {int(p['sample']): p for p in poses}
    rows = []
    expected = {(i, view) for i in samples for view in ('front', 'side', 'back', 'diagonal')}
    for v in views:
        sample, view = int(v['sample']), v['view']
        expected.remove((sample, view))
        lines = (out/f'{sample:02}-{view}.txt').read_text().splitlines()
        if len(lines)!=120 or any(len(line)!=170 or set(line)-set('012345678') for line in lines):
            raise ValueError(f'Invalid grid {sample} {view}')
        metrics = measure(lines)
        if metrics['visible']!=int(v['visible_cells']) or metrics['hits']!=int(v['hit_cells']):
            raise ValueError(f'Grid does not match the current run {sample} {view}')
        for key in ('shoulder','shoulder_hit','shoulder_legacy','shoulder_head'):
            metrics[key] = int(v[key])
        rows.append(dict(sample=sample, skin=v['skin'], slot=v['slot'],
                         pose='run' if v['moving']=='1' else v['posture'], view=view,
                         speed=int(samples[sample]['speed']), **metrics))
    if expected or not rows or not sum(r['head'] for r in rows):
        raise ValueError('Missing views or no visible head')
    with (out/'zones.csv').open('w',newline='') as stream:
        writer=csv.DictWriter(stream,fieldnames=rows[0].keys())
        writer.writeheader()
        writer.writerows(rows)
    for pose in ('stand','crouch','prone','run'):
        group=[r for r in rows if r['pose']==pose]
        def pct(k,base):
            return 100*sum(r[k] for r in group)/max(1,sum(r[base] for r in group))
        centers=[r['center'] for r in group if r['center']]
        print(f"{pose} n={len(group)} uncovered={pct('missed','visible'):.1f}% "
              f"outside={pct('outside','hits'):.1f}% head_zone={pct('head_hit','head'):.1f}% "
              f"head_other={pct('head_other','head'):.1f}% head_miss={pct('head_miss','head'):.1f}% "
              f"center={centers.count('head')}/{len(centers)} "
              f"shoulder_legacy={pct('shoulder_legacy','shoulder'):.1f}% "
              f"shoulder_hit={pct('shoulder_hit','shoulder'):.1f}% "
              f"shoulder_as_head={pct('shoulder_head','shoulder'):.1f}%")
    print(out/'zones.csv')
