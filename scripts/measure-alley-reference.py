#!/usr/bin/env python3
"""Measure passage cross-sections and floor gradients in the private Dust2 OBJ export."""
import argparse
import bisect
import io
import math
import statistics
import zipfile
from maplab.reference_sections import Sections


def measure(obj):
    vertices = []
    sections = [Sections(i) for i in range(3)]
    wall_area = oblique_area = 0.0
    angles = []
    for line in obj:
        fields = line.split()
        if not fields:
            continue
        if fields[0] == b'v':
            vertices.append(tuple(map(float, fields[1:4])))
        if fields[0] != b'f':
            continue
        points = [vertices[int(token.split(b'/')[0])-1] for token in fields[1:]]
        normal = [sum((a[(i+1)%3]-b[(i+1)%3])*(a[(i+2)%3]+b[(i+2)%3])
                      for a, b in zip(points, points[1:]+points[:1])) for i in range(3)]
        length = math.hypot(*normal)
        if length:
            if abs(normal[2])/length < math.sin(math.radians(1)):
                wall_area += length
                angle = math.degrees(math.atan2(abs(normal[1]), abs(normal[0])))
                angle = min(angle, 90-angle)
                if angle > 5:
                    oblique_area += length
                    angles.append((angle, length))
            for section in sections:
                section.add(points, [n/length for n in normal])

    running = 0.0
    quantiles = []
    for angle, area in sorted(angles):
        running += area
        while len(quantiles) < 3 and running >= oblique_area * (.1, .5, .9)[len(quantiles)]:
            quantiles.append(round(angle, 1))
    print('oblique share of vertical face area: %.1f%%' % (100*oblique_area/wall_area),
          'departure from cardinal axes P10/P50/P90 (degrees):', quantiles)

    widths, slopes = [], []
    xs, ys, _ = zip(*vertices)
    for x0 in range(math.floor(min(xs)), math.ceil(max(xs)), 16):
        for y0 in range(math.floor(min(ys)), math.ceil(max(ys)), 16):
            x, y = x0+.37, y0+.61
            hits = sections[2].hits(x, y)
            for i, (z, nz) in enumerate(hits):
                if nz < math.cos(math.radians(35)):
                    continue
                if any(z+1 < above < z+72 for above, _ in hits[i+1:]):
                    continue
                spans = []
                for p, cuts in ((x, sections[0].hits(y, z+56)), (y, sections[1].hits(z+56, x))):
                    coords = [c for c, _ in cuts]
                    j = bisect.bisect_left(coords, p)
                    if 0 < j < len(coords):
                        spans.append((coords[j]-coords[j-1], (coords[j]+coords[j-1])/2-p))
                if spans:
                    width, off_center = min(spans)
                    if width >= 32 and abs(off_center) <= max(8, width*.1):
                        widths.append(width)
                        slopes.append(math.degrees(math.acos(min(1., nz))))
                break  # Only the lowest standing-height floor at each XY.
    def summary(values):
        q = statistics.quantiles(values, n=10)
        return tuple(round(v, 2) for v in (q[0], statistics.median(values), q[8]))
    print('centre samples:', len(widths), 'width P10/P50/P90 (OBJ units):', summary(widths))
    inclined = [s for s in slopes if s >= 3]
    print('inclined samples:', len(inclined), 'slope P10/P50/P90 (degrees):', summary(inclined))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('zip', help='de_dust2-cs-map.zip')
    with zipfile.ZipFile(parser.parse_args().zip) as outer:
        with zipfile.ZipFile(io.BytesIO(outer.read('source/de_dust2.zip'))) as inner:
            with inner.open('de_dust2.obj') as obj:
                measure(obj)
