#!/usr/bin/env python3
"""Measure a multilayer surface graph from a local Z-up Crafty OBJ or Dust2 ZIP."""

import argparse
import io
import json
import math
import statistics
import zipfile
from collections import defaultdict
from pathlib import Path

from maplab.reference_sections import Sections

STEP = 24
HEADROOM = 74
MAX_STEP = 16
DIRECTIONS = ((STEP, 0), (0, STEP))
OFFSETS = DIRECTIONS + ((-STEP, 0), (0, -STEP))


def metres(value):
    return round(value * 0.0254, 3)


def obj_lines(path):
    if path.suffix.lower() == ".obj":
        return path.read_bytes().splitlines()
    with zipfile.ZipFile(path) as outer:
        with zipfile.ZipFile(io.BytesIO(outer.read("source/de_dust2.zip"))) as inner:
            return inner.read("de_dust2.obj").splitlines()


def mesh_sections(path):
    sections = [Sections(axis) for axis in range(3)]
    vertices = []
    for line in obj_lines(path):
        fields = line.split()
        if not fields:
            continue
        if fields[0] == b"v":
            vertices.append(tuple(map(float, fields[1:4])))
        if fields[0] != b"f":
            continue
        indices = [int(field.split(b"/")[0]) for field in fields[1:]]
        points = [vertices[index - 1 if index > 0 else index] for index in indices]
        pairs = list(zip(points, points[1:] + points[:1]))
        normal = [
            sum((a[(i + 1) % 3] - b[(i + 1) % 3]) *
                (a[(i + 2) % 3] + b[(i + 2) % 3]) for a, b in pairs)
            for i in range(3)
        ]
        length = math.hypot(*normal)
        if length:
            for section in sections:
                section.add(points, [value / length for value in normal])
    return sections, vertices


def floor_samples(sections, vertices):
    floors = defaultdict(list)
    clearance = {}
    xs, ys, _ = zip(*vertices)
    # Offset the lattice slightly to avoid sampling exactly on OBJ polygon seams.
    for x in range(math.floor(min(xs) / STEP) * STEP + STEP // 2, math.ceil(max(xs)), STEP):
        for y in range(math.floor(min(ys) / STEP) * STEP, math.ceil(max(ys)), STEP):
            hits = sections[2].hits(x + .31, y + .47)
            for z, normal_z in hits:
                if normal_z < .72 or any(abs(z - h) < 1 for h in floors[x, y]):
                    continue
                ceiling = next((h for h, _ in hits if h > z + 1), math.inf)
                if ceiling - z >= HEADROOM:
                    floors[x, y].append(z)
                    clearance[x, y, z] = ceiling - z
    return floors, clearance


def link_clear(sections, p, q):
    x, y, z = p
    u, _, h = q
    if abs(z - h) > MAX_STEP:
        return False
    for eye in (16, 45, 68):
        level = max(z, h) + eye
        for offset in (-12, 0, 12):
            if x != u:
                start, cuts = x + .31, sections[0].hits(y + .47 + offset, level)
            else:
                start, cuts = y + .47, sections[1].hits(level, x + .31 + offset)
            if any(start < value < start + STEP for value, _ in cuts):
                return False
    return True


def components(points, neighbors):
    remaining = set(points)
    while remaining:
        seed = min(remaining)
        remaining.remove(seed)
        group = [seed]
        for point in group:
            for neighbor in sorted(neighbors(point)):
                if neighbor in remaining:
                    remaining.remove(neighbor)
                    group.append(neighbor)
        yield group


def surface_boundary(points, adjacency):
    segments = []
    members = set(points)
    for x, y, z in sorted(points):
        internal = {(u - x, v - y) for u, v, h in adjacency[x, y, z] if (u, v, h) in members}
        for dx, dy in OFFSETS:
            if (dx, dy) not in internal:
                segments.append([
                    [metres(x + .31 + (dx + dy * side) / 2),
                     metres(y + .47 + (dy - dx * side) / 2), metres(z)]
                    for side in (-1, 1)
                ])
    return segments


def build(path):
    sections, vertices = mesh_sections(path)
    floors, clearance = floor_samples(sections, vertices)
    adjacency = {p: set() for p in clearance}
    for x, y, z in clearance:
        for dx, dy in DIRECTIONS:
            for h in floors.get((x + dx, y + dy), ()):
                p, q = (x, y, z), (x + dx, y + dy, h)
                if link_clear(sections, p, q):
                    adjacency[p].add(q)
                    adjacency[q].add(p)
    main = max(components(adjacency, adjacency.__getitem__), key=len)
    # Elevation bands are provisional segmentation. Retain every sample and transition.
    band = {p: math.floor((p[2] + 32) / 64) for p in main}
    groups = list(components(main, lambda p: (q for q in adjacency[p] if band[p] == band[q])))
    groups.sort(key=lambda group: (band[group[0]], -len(group), min(group)))
    owners = {p: index for index, group in enumerate(groups, 1) for p in group}
    surfaces = []
    for index, group in enumerate(groups, 1):
        surfaces.append({
            "id": index,
            "area_m2": round(len(group) * (STEP * .0254) ** 2, 1),
            "covered_within_5m_ratio": round(sum(clearance[p] < 5 / .0254 for p in group) / len(group), 3),
            "boundary_segments_xyz_m": surface_boundary(group, adjacency),
            "floor_samples": [[metres(x + .31), metres(y + .47), metres(z),
                               metres(clearance[x, y, z]) if math.isfinite(clearance[x, y, z]) else None]
                              for x, y, z in sorted(group)],
        })

    connections = defaultdict(list)
    for p in sorted(main):
        for q in sorted(adjacency[p]):
            a, b = owners[p], owners[q]
            if a < b:
                connections[a, b].append([
                    [metres(x + .31), metres(y + .47), metres(z)] for x, y, z in (p, q)
                ])

    overlaps = defaultdict(dict)
    for (x, y), levels in sorted(floors.items()):
        members = [(x, y, z) for z in levels if (x, y, z) in owners]
        for lower, upper in zip(members, members[1:]):
            headroom = clearance[lower]
            if (owners[lower] != owners[upper] and upper not in adjacency[lower]
                    and headroom <= upper[2] - lower[2] + 1):
                overlaps[owners[lower], owners[upper]][x, y] = (lower, upper)
    stacked = []
    for (a, b), cells in sorted(overlaps.items()):
        def overlap_neighbors(cell):
            x, y = cell
            lower, upper = cells[cell]
            for dx, dy in OFFSETS:
                neighbor = x + dx, y + dy
                if neighbor in cells:
                    p, q = cells[neighbor]
                    if p in adjacency[lower] and q in adjacency[upper]:
                        yield neighbor

        for patch in components(cells, overlap_neighbors):
            pairs = [cells[cell] for cell in patch]
            stacked.append({
                "lower": a, "upper": b,
                "area_m2": round(len(patch) * (STEP * .0254) ** 2, 1),
                "vertical_separation_m": metres(statistics.median(q[2] - p[2] for p, q in pairs)),
                "typical_lower_clearance_m": metres(statistics.median(clearance[p] for p, _ in pairs)),
                "upper_open_within_5m_ratio": round(sum(clearance[q] >= 5 / .0254 for _, q in pairs) / len(pairs), 3),
                "cells_xy_m": [[metres(x + .31), metres(y + .47)] for x, y in sorted(patch)],
            })
    return {
        "source": path.name,
        "sample_spacing_m": metres(STEP),
        "sample_standing_clearance_m": metres(HEADROOM),
        "floor_sample_columns": ["x_m", "y_m", "z_m", "clearance_m"],
        "surfaces": surfaces,
        "connections": [{"from": a, "to": b, "contact_pairs_xyz_m": pairs}
                        for (a, b), pairs in sorted(connections.items())],
        "stacked_surfaces": sorted(stacked, key=lambda patch: -patch["area_m2"]),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    graph = build(args.source)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(graph, separators=(",", ":"), allow_nan=False) + "\n")
    for field in ("surfaces", "connections", "stacked_surfaces"):
        print(f"{field}: {len(graph[field])}")


if __name__ == "__main__":
    main()
