#!/usr/bin/env python3
"""Build a private, local Alleys surface recipe and patrol path from the Crafty Dust2 export."""
import argparse
from collections import deque
import io
import math
from pathlib import Path
import struct
import zipfile

from alleys_reference_sections import Sections

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'Saved/References/OfflineAlleys'
SCALE = 2.54  # A 72-unit standing player corresponds to 182.88 cm.


def world(p):
    return ((p[0]+320)*SCALE, (1120-p[1])*SCALE, (p[2]+192)*SCALE)


def convert(path):
    vertices, uv, triangles, crate = [], [], [], []
    sections = [Sections(i) for i in range(3)]
    with zipfile.ZipFile(path) as outer:
        with zipfile.ZipFile(io.BytesIO(outer.read('source/de_dust2.zip'))) as inner:
            lines = inner.read('de_dust2.obj').decode().splitlines()
        for line in lines:
            w = line.split()
            if not w:
                continue
            if w[0] == 'v':
                vertices.append(tuple(map(float, w[1:4])))
            elif w[0] == 'vt':
                uv.append(tuple(map(float, w[1:3])))
            elif w[0] == 'g':
                group = w[1]
            elif w[0] == 'usemtl':
                material = int(w[1].removeprefix('material_'))
            elif w[0] == 'f':
                corners = [tuple(int(k)-1 for k in token.split('/')[:2]) for token in w[1:]]
                pts = [vertices[v] for v, _ in corners]
                normal = [sum((a[(i+1)%3]-b[(i+1)%3])*(a[(i+2)%3]+b[(i+2)%3])
                              for a,b in zip(pts,pts[1:]+pts[:1])) for i in range(3)]
                length = math.hypot(*normal)
                if length < 1e-5:
                    continue
                for section in sections:
                    section.add(pts,[v/length for v in normal])
                if group == 'BSP_Object.model_36':  # A complete six-face wooden crate.
                    crate.extend(world(p) for p in pts)
                    continue
                # Crafty exports BSP faces as convex polygons. Reflect Y and restore CCW orientation.
                for j in range(1,len(corners)-1):
                    tri = []
                    for v,t in (corners[0],corners[j+1],corners[j]):
                        tri.extend((*world(vertices[v]),uv[t][0],1-uv[t][1]))
                    ab = [tri[k+5]-tri[k] for k in range(3)]
                    ac = [tri[k+10]-tri[k] for k in range(3)]
                    if math.hypot(*(ab[(k+1)%3]*ac[(k+2)%3]-ab[(k+2)%3]*ac[(k+1)%3] for k in range(3))) > .01:
                        triangles.append(struct.pack('<i15f',material,*tri))
        starts,route = navigation(sections)
        OUT.mkdir(parents=True,exist_ok=True)
        for i in range(34):
            (OUT/f'material_{i}.png').write_bytes(outer.read(f'textures/de_dust2_material_{i}.png'))
    box = [fn(col) for fn in (min,max) for col in zip(*crate)]
    data = bytearray(struct.pack('<4siii6f',b'ERD1',len(triangles),len(starts[0]),len(route),*box))
    for group in [*starts,route]:
        for p in group:
            data.extend(struct.pack('<3f',*world(p)))
    data.extend(b''.join(triangles))
    temporary = OUT/'district.tmp'
    temporary.write_bytes(data)
    temporary.replace(OUT/'district.bin')
    print(f'{len(triangles)} triangles, {len(starts[0])} starts/team, {len(route)} patrol points, {OUT}')


def navigation(sections):
    # A sampled navigation graph over *each* floor with standing headroom, including stacked floors.
    step = 32
    floors = {}
    for x in range(-2544,1920,step):
        for y in range(-1520,3776,step):
            hits = sections[2].hits(x+.31,y+.47)
            levels = []
            for i,(z,nz) in enumerate(hits):
                if nz < .72 or any(z+1<h<z+74 for h,_ in hits[i+1:]):
                    continue
                if all(abs(z-h)>1 for h in levels):
                    levels.append(z)
            if levels:
                floors[x,y] = levels

    def links(p):
        x,y,z = p
        for dx,dy in ((step,0),(-step,0),(0,step),(0,-step)):
            for h in floors.get((x+dx,y+dy),[]):
                if abs(h-z)>20:
                    continue
                span = (x,x+dx) if dx else (y,y+dy)
                section = sections[0] if dx else sections[1]
                for offset in (-14,0,14):
                    eye = max(z,h)+34
                    cuts = section.hits(y+offset+.47,eye) if dx else section.hits(eye,x+offset+.31)
                    if any(min(span)-1<c<max(span)+1 for c,_ in cuts):
                        break
                else:
                    yield x+dx,y+dy,h

    def bank(target):
        candidates = sorted((math.dist((x,y,z),target),(x,y,z)) for (x,y),zs in floors.items() for z in zs)
        for _,(x,y,z) in candidates:
            group = [(x+dx,y+dy,z) for dx in (-64,-32,0,32,64) for dy in (0,32)]
            if all(any(abs(h-z)<.1 for h in floors.get((a,b),[])) for a,b,_ in group):
                if all(len(list(links(p)))>=4 for p in group):
                    return group
        raise ValueError('no clear spawn bank')

    alpha,omega = bank((-540,-800,128)),bank((360,2260,-96))
    first,last = alpha[4],omega[4]
    parents = {first:None}
    todo = deque([first])
    while todo and last not in parents:
        p = todo.popleft()
        for q in links(p):
            if q not in parents:
                parents[q]=p
                todo.append(q)
    if last not in parents:
        raise ValueError(f'no continuous walk between {first} and {last}')
    path=[]
    p=last
    while p is not None:
        path.append(p)
        p=parents[p]
    path.reverse()
    route=[path[0]]
    for a,b,c in zip(path,path[1:],path[2:]):
        if any(abs(a[k]+c[k]-2*b[k])>.1 for k in range(3)):
            route.append(b)
    route.append(path[-1])
    print('OBJ spawn banks',first,last)
    return (alpha,omega),route


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('zip',type=Path)
    convert(parser.parse_args().zip)
