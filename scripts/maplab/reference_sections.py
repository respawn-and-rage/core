"""Axis-aligned intersections with polygon faces from the reference model."""
import math
from collections import defaultdict
from functools import lru_cache


class Sections:
    """Faces bucketed in the plane perpendicular to one measurement ray."""

    def __init__(self, axis):
        self.axes = ((axis + 1) % 3, (axis + 2) % 3, axis)
        self.buckets = defaultdict(list)

    def add(self, points, normal):
        u, v, h = self.axes
        if abs(normal[h]) < 1e-6:
            return
        polygon = [(p[u], p[v]) for p in points]
        first = points[0]
        offset = sum(n * x for n, x in zip(normal, first)) / normal[h]
        face = polygon, offset, normal[u] / normal[h], normal[v] / normal[h], normal[2]
        for x in range(math.floor(min(p[u] for p in points)/128), math.floor(max(p[u] for p in points)/128)+1):
            for y in range(math.floor(min(p[v] for p in points)/128), math.floor(max(p[v] for p in points)/128)+1):
                self.buckets[x, y].append(face)

    @lru_cache(maxsize=16384)
    def hits(self, x, y):
        hits = []
        for polygon, offset, dx, dy, nz in self.buckets[math.floor(x/128), math.floor(y/128)]:
            inside = False
            last = polygon[-1]
            for a, b in polygon:
                if (b > y) != (last[1] > y) and x < a + (last[0]-a)*(y-b)/(last[1]-b):
                    inside = not inside
                last = a, b
            if inside:
                hits.append((offset-dx*x-dy*y, nz))
        return sorted(hits)


