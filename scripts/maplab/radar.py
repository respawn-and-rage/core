"""Layout traits read from a radar overview: walkable mask, blocks, corridor widths, a skeleton
graph between the two spawns. Pure PIL plus Python; approximate by design.

Radars have no common scale, so every trait is scale-free: shares, ratios, counts per walk.
The traits describe a family of layouts and never a layout: nothing here is turned into geometry.
"""
from __future__ import annotations

import math
from collections import deque

from PIL import Image, ImageDraw, ImageFilter

from .plan import Graph, disjoint_paths
from .raster import mask_from_cells, shape_traits

GRID = 150          # cells across the radar square
MARGIN = 0.03       # share of the square cut on each side: grid letters and numbers
SMALL_HOLE = 14     # cells: smaller enclosed holes are props, not blocks
ZONE_SHARE = 0.25   # base zone: skeleton nodes within this share of the spawn-to-spawn walk
FLOOR_SHARE = 0.35  # floor threshold between the surround and the median floor
VOID_DELTA = 20     # a hole brighter than the surround by more than this is floor under cover


def luminance(rgb) -> float:
    r, g, b = rgb[:3]
    return 0.299 * r + 0.587 * g + 0.114 * b


def is_t(rgb) -> bool:      # yellow T icon ring
    r, g, b = rgb[:3]
    return r > 180 and g > 150 and b < 100 and r - b > 110 and abs(r - g) < 70


def is_ct(rgb) -> bool:     # blue CT icon ring
    r, g, b = rgb[:3]
    return b > 170 and r < 110 and g > 110 and b - r > 90


def is_site(rgb) -> bool:   # orange or red site markers
    r, g, b = rgb[:3]
    return r > 170 and b < 90 and 40 < g < 160 and r - g > 60


class Radar:
    def __init__(self, path: str, frame=None, threshold: float | None = None):
        im = Image.open(path).convert("RGB")
        w, h = im.size
        if frame is None:
            frame = (0, 0, h, h) if w > h * 1.2 else (0, 0, min(w, h), min(w, h))
        x0, y0, x1, y1 = frame
        m = int((x1 - x0) * MARGIN)
        cut = im.crop((x0 + m, y0 + m, x1 - m, y1 - m))
        side = max(cut.size)
        self.crop = Image.new("RGB", (side, side), (0, 0, 0))  # pad, never stretch
        self.crop.paste(cut, ((side - cut.size[0]) // 2, (side - cut.size[1]) // 2))
        small = self.crop.resize((GRID, GRID), Image.BOX)
        # Icons and markers are read on the cut, then painted out before the floor is thresholded.
        self.t, self.ct, self.sites = self._markers()
        self.spawn_source = "icons"
        if not (self.t and self.ct):
            zones = _green_zones(small)
            if len(zones) >= 2:
                self.t, self.ct = zones[0], zones[1]
                self.spawn_source = "zones"
        lum = small.convert("L").filter(ImageFilter.MedianFilter(3))
        px = list(lum.getdata())
        cols = list(small.getdata())
        # Background level: the radar's surround is near black.
        rim = sorted(px[i] for i in range(GRID * GRID)
                     if i % GRID < 4 or i % GRID >= GRID - 4 or i // GRID < 4 or i // GRID >= GRID - 4)
        self.background = rim[len(rim) // 2]
        if threshold is None:
            # A third of the way from the surround to the typical floor: dark outdoor floors under
            # trees stay floor, grey surrounds of light radars stay outside.
            split = _otsu(px, floor=self.background + 10)
            floor = sorted(v for v in px if v >= split)
            threshold = self.background + FLOOR_SHARE * (floor[len(floor) // 2] - self.background) if floor else split
        self.threshold = threshold
        walk = [1 if v >= self.threshold else 0 for v in px]
        for i, c in enumerate(cols):
            if is_t(c) or is_ct(c) or is_site(c) or is_zone(c):
                walk[i] = 1
        walk = _open_close(walk)
        walk = _largest_component(walk)
        # A hole in the floor is a block only when it is as dark as the surround. Small holes and
        # textured ones (trees, shadows, props) are floor with cover on it.
        label, sizes = _components(walk, value=0)
        shade = [0.0] * len(sizes)
        for i, k in enumerate(label):
            if k >= 0:
                shade[k] += px[i]
        void = [sizes[k] >= SMALL_HOLE and shade[k] / sizes[k] <= self.background + VOID_DELTA for k in range(len(sizes))]
        self.walk = [1 if v or not void[label[i]] else 0 for i, v in enumerate(walk)]
        self.lum = px

    def _markers(self):
        """Spawn icons are rings: a hollow, roughly square blob of icon colour. Site letters share
        the yellow but are not rings."""
        w, h = self.crop.size
        sx, sy = GRID / w, GRID / h
        data = self.crop.load()

        def rings(test):
            mask = bytearray(w * h)
            for y in range(h):
                for x in range(w):
                    if test(data[x, y]):
                        mask[y * w + x] = 1
            seen = bytearray(w * h)
            best = None
            for start in range(w * h):
                if not mask[start] or seen[start]:
                    continue
                q = [start]
                seen[start] = 1
                xs, ys = [], []
                while q:
                    u = q.pop()
                    ux, uy = u % w, u // w
                    xs.append(ux); ys.append(uy)
                    for v in (u - 1, u + 1, u - w, u + w):
                        if 0 <= v < w * h and mask[v] and not seen[v] and abs(v % w - ux) <= 1:
                            seen[v] = 1
                            q.append(v)
                bw, bh = max(xs) - min(xs) + 1, max(ys) - min(ys) + 1
                if not (14 <= bw <= 60 and 14 <= bh <= 60 and 0.75 <= bw / bh <= 1.33):
                    continue
                cx, cy = (max(xs) + min(xs)) // 2, (max(ys) + min(ys)) // 2
                fill = len(xs) / (bw * bh)
                hollow = not mask[cy * w + cx]
                if hollow and fill < 0.6 and (best is None or len(xs) > best[0]):
                    best = (len(xs), cx * sx, cy * sy)
            return None if best is None else (best[1], best[2])

        return rings(is_t), rings(is_ct), 0


def is_zone(rgb) -> bool:   # filled green spawn zones of the flat radar style (pale on some)
    r, g, b = rgb[:3]
    return g > 90 and g - r > 18 and g - b > 14


def _green_zones(small: Image.Image):
    """Centres of the two largest green zones at least a fifth of the radar apart."""
    cols = list(small.getdata())
    mask = [1 if is_zone(c) else 0 for c in cols]
    label, sizes = _components(mask)
    found = []
    for k in sorted(range(len(sizes)), key=lambda k: -sizes[k]):
        if sizes[k] < 6:
            break
        cells = [i for i, l in enumerate(label) if l == k]
        c = (sum(i % GRID for i in cells) / len(cells), sum(i // GRID for i in cells) / len(cells))
        if all(math.dist(c, f) > GRID / 5 for f in found):
            found.append(c)
        if len(found) == 2:
            break
    return found


def _otsu(values, floor=0) -> float:
    hist = [0] * 256
    for v in values:
        hist[min(255, int(v))] += 1
    total = len(values)
    sum_all = sum(i * h for i, h in enumerate(hist))
    w_b = sum_b = 0
    best, best_t = -1.0, 0
    for t in range(256):
        w_b += hist[t]
        if w_b == 0 or w_b == total:
            continue
        sum_b += t * hist[t]
        m_b = sum_b / w_b
        m_f = (sum_all - sum_b) / (total - w_b)
        between = w_b * (total - w_b) * (m_b - m_f) ** 2
        if between > best:
            best, best_t = between, t
    return max(floor, best_t)


def _neighbours(i):
    x, y = i % GRID, i // GRID
    if x > 0:
        yield i - 1
    if x < GRID - 1:
        yield i + 1
    if y > 0:
        yield i - GRID
    if y < GRID - 1:
        yield i + GRID


def _erode(m):
    return [1 if v and all(m[j] for j in _neighbours(i)) and len(list(_neighbours(i))) == 4 else 0 for i, v in enumerate(m)]


def _dilate(m):
    return [1 if v or any(m[j] for j in _neighbours(i)) else 0 for i, v in enumerate(m)]


def as_radar(fine: Image.Image) -> Image.Image:
    """A floor drawing ('L', 255 floor, 0 void, any multiple of GRID across) read the way a radar is:
    box-averaged to GRID cells, median-filtered and thresholded at FLOOR_SHARE, opened and closed,
    its largest floor kept and holes under SMALL_HOLE cells counted as floor. A wall thinner than a
    cell then reads as floor, as it does on a radar."""
    lum = fine.resize((GRID, GRID), Image.BOX).filter(ImageFilter.MedianFilter(3))
    walk = _largest_component(_open_close([1 if v >= FLOOR_SHARE * 255 else 0 for v in lum.getdata()]))
    label, sizes = _components(walk, value=0)
    walk = [1 if v or sizes[label[i]] < SMALL_HOLE else 0 for i, v in enumerate(walk)]
    return mask_from_cells(walk)


def _open_close(m):
    m = _dilate(_erode(m))        # drop grid lines and specks
    return _erode(_dilate(m))     # close thin seams between floor tiles


def _components(m, value=1):
    label = [-1] * len(m)
    sizes = []
    for i, v in enumerate(m):
        if v != value or label[i] >= 0:
            continue
        k = len(sizes)
        label[i] = k
        q = deque([i])
        n = 0
        while q:
            u = q.popleft()
            n += 1
            for j in _neighbours(u):
                if m[j] == value and label[j] < 0:
                    label[j] = k
                    q.append(j)
        sizes.append(n)
    return label, sizes


def _largest_component(m):
    label, sizes = _components(m)
    if not sizes:
        return m
    keep = max(range(len(sizes)), key=lambda k: sizes[k])
    return [1 if label[i] == keep else 0 for i in range(len(m))]


def distance(m):
    """Chamfer distance (cells) from each walkable cell to the nearest non-walkable one."""
    inf = 10 ** 6
    d = [0 if not v else inf for v in m]
    for y in range(GRID):
        for x in range(GRID):
            i = y * GRID + x
            if d[i]:
                if x > 0: d[i] = min(d[i], d[i - 1] + 1)
                if y > 0: d[i] = min(d[i], d[i - GRID] + 1)
                if x == 0 or y == 0: d[i] = min(d[i], 1)
    for y in range(GRID - 1, -1, -1):
        for x in range(GRID - 1, -1, -1):
            i = y * GRID + x
            if d[i]:
                if x < GRID - 1: d[i] = min(d[i], d[i + 1] + 1)
                if y < GRID - 1: d[i] = min(d[i], d[i + GRID] + 1)
                if x == GRID - 1 or y == GRID - 1: d[i] = min(d[i], 1)
    return d


def skeleton(m):
    """Zhang-Suen thinning on the grid."""
    s = list(m)

    def at(x, y):
        return s[y * GRID + x] if 0 <= x < GRID and 0 <= y < GRID else 0

    changed = True
    while changed:
        changed = False
        for step in (0, 1):
            kill = []
            for y in range(GRID):
                for x in range(GRID):
                    if not s[y * GRID + x]:
                        continue
                    p = [at(x, y - 1), at(x + 1, y - 1), at(x + 1, y), at(x + 1, y + 1),
                         at(x, y + 1), at(x - 1, y + 1), at(x - 1, y), at(x - 1, y - 1)]
                    b = sum(p)
                    if b < 2 or b > 6:
                        continue
                    a = sum(1 for k in range(8) if p[k] == 0 and p[(k + 1) % 8] == 1)
                    if a != 1:
                        continue
                    if step == 0 and (p[0] * p[2] * p[4] or p[2] * p[4] * p[6]):
                        continue
                    if step == 1 and (p[0] * p[2] * p[6] or p[0] * p[4] * p[6]):
                        continue
                    kill.append(y * GRID + x)
            for i in kill:
                s[i] = 0
            changed = changed or bool(kill)
    return s


def _n8(i):
    x, y = i % GRID, i // GRID
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            if (dx or dy) and 0 <= x + dx < GRID and 0 <= y + dy < GRID:
                yield (y + dy) * GRID + x + dx


def skeleton_graph(sk, prune: int = 4):
    """Junctions and ends of the skeleton become nodes; runs between them become edges with a
    length in cells. Spurs shorter than `prune` cells are dropped first (wall noise)."""
    sk = list(sk)
    for _ in range(prune):
        ends = [i for i, v in enumerate(sk) if v and sum(sk[j] for j in _n8(i)) <= 1]
        for i in ends:
            sk[i] = 0
    on = [i for i, v in enumerate(sk) if v]
    degree = {i: sum(sk[j] for j in _n8(i)) for i in on}
    nodes = [i for i in on if degree[i] != 2]
    index = {}
    # Neighbouring junction pixels are one junction.
    groups = []
    for i in nodes:
        if i in index:
            continue
        k = len(groups)
        q = [i]
        index[i] = k
        members = []
        while q:
            u = q.pop()
            members.append(u)
            for j in _n8(u):
                if j in degree and degree[j] != 2 and j not in index:
                    index[j] = k
                    q.append(j)
        groups.append(members)
    edges = {}
    visited = set()
    for g, members in enumerate(groups):
        for u in members:
            for v in _n8(u):
                if v not in degree or v in index or (u, v) in visited:
                    continue
                prev, cur, length = u, v, (1.0 if abs(v - u) in (1, GRID) else math.sqrt(2))
                path = [u, v]
                while cur not in index:
                    nxt = [w for w in _n8(cur) if w in degree and w != prev and w not in path[-3:]]
                    if not nxt:
                        break
                    prev, cur = cur, nxt[0]
                    path.append(cur)
                    length += 1.0 if abs(cur - prev) in (1, GRID) else math.sqrt(2)
                visited.add((u, v))
                if cur in index and index[cur] != g:
                    if len(path) > 1:
                        visited.add((cur, path[-2]))
                    key = (min(g, index[cur]), max(g, index[cur]))
                    edges[key] = min(edges.get(key, 1e9), length)
    centres = [(sum(i % GRID for i in m) / len(m), sum(i // GRID for i in m) / len(m)) for m in groups]
    return centres, [(a, b, l) for (a, b), l in edges.items()]


def traits(r: Radar) -> dict:
    """Shape traits shared with plans (raster.shape_traits), plus the skeleton graph's ways and walk."""
    m = r.walk
    area = sum(m)
    shape = shape_traits(mask_from_cells(m))
    shape.pop("_area", None)
    label, sizes = _components(m, value=0)
    border = {label[x] for x in range(GRID)} | {label[(GRID - 1) * GRID + x] for x in range(GRID)} | \
             {label[y * GRID] for y in range(GRID)} | {label[y * GRID + GRID - 1] for y in range(GRID)}
    blocks = [sz for k, sz in enumerate(sizes) if k not in border and sz >= 4]
    sk = skeleton(m)
    centres, gedges = skeleton_graph(sk)
    n, e = len(centres), len(gedges)
    cycles = max(0, e - n + _graph_parts(n, gedges))
    lum = [r.lum[i] for i in range(len(m)) if m[i]]
    mean = sum(lum) / len(lum)
    spread = math.sqrt(sum((v - mean) ** 2 for v in lum) / len(lum))
    out = dict(shape)
    out.update({
        "blocks": len(blocks),
        "cycles": cycles,
        "cycles_per_100_cells_walk": 100 * cycles / math.sqrt(area),
        "height_contrast": spread / max(1.0, mean),
    })
    if r.t and r.ct:
        straight = math.dist(r.t, r.ct)
        out["spawn_span_rel"] = straight / math.sqrt(area)
        # A spawn is left through a zone, as the game's base zones: every skeleton node within a
        # quarter of the spawn-to-spawn walk, so a spawn at the end of a corridor still counts the
        # ways that split after it.
        st, sc = _zone(centres, r.t, 0)[:1], _zone(centres, r.ct, 0)[:1]
        span = _shortest(n, gedges, st, sc) if st and sc and st != sc else -1
        zt = zc = []
        if span > 0:
            dt, dc = _walks(n, gedges, st[0]), _walks(n, gedges, sc[0])
            zt = [k for k in range(n) if dt[k] <= ZONE_SHARE * span]
            zc = [k for k in range(n) if dc[k] <= ZONE_SHARE * span and k not in zt]
        if zt and zc:
            # Walk between the spawns' own nodes over their straight distance.
            gap = math.dist(centres[st[0]], centres[sc[0]])
            out["route_tortuosity"] = span / max(1.0, gap)
            out["ways"] = _disjoint(n, gedges, zt, zc)
    out["_graph"] = {"nodes": centres, "edges": gedges}
    return out


def _graph_parts(n, edges):
    root = list(range(n))

    def f(x):
        while root[x] != x:
            root[x] = root[root[x]]
            x = root[x]
        return x
    for a, b, _ in edges:
        root[f(a)] = f(b)
    return len({f(i) for i in range(n)}) if n else 0


def _zone(centres, p, reach):
    if not centres:
        return []
    near = [k for k in range(len(centres)) if math.dist(centres[k], p) <= reach]
    return near or [min(range(len(centres)), key=lambda k: math.dist(centres[k], p))]


def _walks(n, edges, s0):
    import heapq
    near = [[] for _ in range(n)]
    for a, b, l in edges:
        near[a].append((b, l)); near[b].append((a, l))
    best = [math.inf] * n
    best[s0] = 0
    h = [(0, s0)]
    while h:
        d, u = heapq.heappop(h)
        if d > best[u]:
            continue
        for v, l in near[u]:
            if d + l < best[v]:
                best[v] = d + l
                heapq.heappush(h, (d + l, v))
    return best


def _shortest(n, edges, src, dst):
    import heapq
    near = [[] for _ in range(n)]
    for a, b, l in edges:
        near[a].append((b, l)); near[b].append((a, l))
    best = [math.inf] * n
    h = []
    for s0 in src:
        best[s0] = 0
        h.append((0, s0))
    goal = set(dst)
    while h:
        d, u = heapq.heappop(h)
        if u in goal:
            return d
        if d > best[u]:
            continue
        for v, l in near[u]:
            if d + l < best[v]:
                best[v] = d + l
                heapq.heappush(h, (d + l, v))
    return -1


def _disjoint(n, edges, src, dst, limit=6):
    """Vertex-disjoint walks between the spawn zones (unit capacities outside them)."""
    g = Graph(n)
    for a, b, l in edges:
        g.add(a, b, l)
    return disjoint_paths(g, src, dst, limit)


def overlay(r: Radar, t: dict, scale: int = 3) -> Image.Image:
    """Radar beside what was read: floor, blocks, skeleton graph and spawns."""
    size = GRID * scale
    left = r.crop.resize((size, size))
    right = Image.new("RGB", (GRID, GRID), (18, 18, 20))
    px = right.load()
    for i, v in enumerate(r.walk):
        if v:
            px[i % GRID, i // GRID] = (95, 98, 104)
    right = right.resize((size, size), Image.NEAREST)
    d = ImageDraw.Draw(right)
    g = t["_graph"]
    for a, b, _ in g["edges"]:
        (ax, ay), (bx, by) = g["nodes"][a], g["nodes"][b]
        d.line([(ax * scale, ay * scale), (bx * scale, by * scale)], fill=(240, 200, 60), width=2)
    for x, y in g["nodes"]:
        d.ellipse([x * scale - 2, y * scale - 2, x * scale + 2, y * scale + 2], fill=(240, 240, 240))
    for p, c in ((r.t, (235, 190, 40)), (r.ct, (60, 150, 235))):
        if p:
            d.ellipse([p[0] * scale - 7, p[1] * scale - 7, p[0] * scale + 7, p[1] * scale + 7], outline=c, width=3)
    out = Image.new("RGB", (size * 2 + 8, size), (0, 0, 0))
    out.paste(left, (0, 0))
    out.paste(right, (size + 8, 0))
    return out
