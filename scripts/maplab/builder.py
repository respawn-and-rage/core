"""The Planned builder's first step, in the lab: the grid it lays a plan on and whether the plan's
ways fit the area budget there (ERPlannedTown.cpp FPlannedGrid::Fit, Open, BuildPlannedTry).

BuildPlannedTry rejects a plan whose ways alone (an open field: its whole field less rocks), at the
smallest pitch, cover more than the budget allows ("open ground above budget at the smallest
pitch"), before any geometry exists. The lab scores only plans that pass, so MAP-Elites does not
fill its archive with plans no arena holds.
Lengths are in centimetres, as in the C++; the TacticalPlan.Archive test builds what the lab keeps.
"""
from __future__ import annotations

from . import plan as P

BASE_MARGIN, BASE_COURT_HALF, ROOM_HALF = 900.0, 650.0, 300.0
SQUARE = 0.22
# FERUrbanTownRecipe defaults (every template but Town plays the default kit: PlannedKit).
STREET, ALLEY, DOOR = 600.0, 350.0, 200.0
# Per builder style: way width scale and the solid kept between unrelated parts (FPlannedStyle).
WAY_SCALE = {"corridors": 1.0, "yards": 0.75, "open": 1.0}
MASS_MIN = {"corridors": 400.0, "yards": 60.0, "open": 150.0}
TIGHT = {"corridors": False, "yards": True, "open": True}
FIELD_ROW_STRETCH = 1.4
BUDGET_SLACK = 1.08


def target_cm2(team: int) -> float:
    """ERProcedural::PlannedAreaM2 in cm^2."""
    return max(2000.0, P.f32(P.f32(team * 2000.0) * P.f32(P.AREA_DENSITY["Town"]))) * 10000.0


def union_area(rects: list) -> float:
    """UnionArea: exact area of a union of (x0, y0, x1, y1), by vertical slabs."""
    xs = sorted(x for r in rects for x in (r[0], r[2]))
    area = 0.0
    for x0, x1 in zip(xs, xs[1:]):
        if x1 - x0 <= 0:
            continue
        mid = (x0 + x1) * 0.5
        spans = sorted((r[1], r[3]) for r in rects if r[0] < mid < r[2])
        covered, start, end, live = 0.0, 0.0, 0.0, False
        for a, b in spans:
            if not live:
                start, end, live = a, b, True
            elif a > end:
                covered += end - start
                start, end = a, b
            else:
                end = max(end, b)
        if live:
            covered += end - start
        area += covered * (x1 - x0)
    return area


class Grid:
    """FPlannedGrid: grid lines placed by Fit, open ground by Open."""

    def __init__(self, p: P.Plan, routes: list, style: str, px: float, py: float):
        self.p, self.routes, self.style = p, routes, style
        scale = WAY_SCALE[style]
        self.street, self.alley, self.covered = STREET * scale, ALLEY * scale, max(DOOR + 200.0, 420.0)
        self.px, self.py = px, py
        self.cmax = max(1, max(abs(n.col) for n in p.nodes))
        self.rmax = max(1, max(abs(n.row) for n in p.nodes))
        self.col_x: list[float] = []
        self.row_y: list[float] = []

    def width(self, kind: int) -> float:
        return self.street if kind == P.STREET else (self.covered if kind == P.COVERED else self.alley)

    def node_half(self, i: int) -> float:
        n = self.p.nodes[i]
        small = min(self.px, self.py)
        if n.role == P.MID:
            return max(self.street * 0.75, small * (SQUARE + 0.10))
        if n.role == P.PLAZA:
            return max(self.street * 0.9, small * (SQUARE + 0.16))
        half = self.alley * 0.5
        for e in self.p.edges:
            if (e.a == i or e.b == i) and self.p.on_ground(e):
                half = max(half, self.width(e.kind) * 0.5)
        if n.role != P.CHOKE:
            half = max(half, small * SQUARE)
        return half

    def at(self, col: int, row: int):
        return self.col_x[col + self.cmax], self.row_y[row + self.rmax]

    def base(self, team: int):
        bx, by = self.at(*self._cell(self.p.base(team)))
        side = -1.0 if team == 0 else 1.0
        near, far = by + side * BASE_MARGIN, by - side * self.street * 0.5
        return (bx - BASE_COURT_HALF, min(near, far), bx + BASE_COURT_HALF, max(near, far))

    def _cell(self, i: int):
        n = self.p.nodes[i]
        return n.col, n.row

    def fit(self) -> bool:
        p, mass = self.p, MASS_MIN[self.style]
        parts = []  # (min col,row), (max col,row), lo (x,y), hi (x,y), owners
        for i, n in enumerate(p.nodes):
            if n.level != P.GROUND:
                continue
            h = self.node_half(i)
            lo, hi = (h, h), (h, h)
            if n.role == P.BASE:
                near, far = BASE_MARGIN, self.street * 0.5
                lo = (BASE_COURT_HALF, near if n.team == 0 else far)
                hi = (BASE_COURT_HALF, far if n.team == 0 else near)
            parts.append(((n.col, n.row), (n.col, n.row), lo, hi, {i}))
        for ei, e in enumerate(p.edges):
            path = self.routes[ei]
            h = self.width(e.kind) * 0.5
            for a, b in zip(path, path[1:]):
                owners = {-1 - ei}
                for q in (a, b):
                    found = p.find(q[0], q[1])
                    if found >= 0:
                        owners.add(found)
                parts.append(((min(a[0], b[0]), min(a[1], b[1])), (max(a[0], b[0]), max(a[1], b[1])), (h, h), (h, h), owners))
        pairs = []
        for ai in range(len(parts)):
            for bi in range(ai + 1, len(parts)):
                pa, qa = parts[ai], parts[bi]
                if pa[4] & qa[4]:
                    continue
                sx = max(0, qa[0][0] - pa[1][0], pa[0][0] - qa[1][0])
                sy = max(0, qa[0][1] - pa[1][1], pa[0][1] - qa[1][1])
                if max(sx, sy) <= 3:
                    pairs.append((ai, bi))
        gx, gy = [self.px] * (2 * self.cmax), [self.py] * (2 * self.rmax)

        def place(gaps, half):
            lines = [0.0]
            for g in gaps:
                lines.append(lines[-1] + g)
            centre = lines[half]
            return [v - centre for v in lines]

        def clear(p0, p1, plo, phi, q0, q1, qlo, qhi, lines, half):
            if p1 < q0:
                return lines[q0 + half] - lines[p1 + half] - phi - qlo, (p1 + half, q0 + half)
            if q1 < p0:
                return lines[p0 + half] - lines[q1 + half] - qhi - plo, (q1 + half, p0 + half)
            return None, None

        for _ in range(64):
            self.col_x, self.row_y = place(gx, self.cmax), place(gy, self.rmax)
            changed = False
            for ai, bi in pairs:
                pa, qa = parts[ai], parts[bi]
                cx, spx = clear(pa[0][0], pa[1][0], pa[2][0], pa[3][0], qa[0][0], qa[1][0], qa[2][0], qa[3][0], self.col_x, self.cmax)
                cy, spy = clear(pa[0][1], pa[1][1], pa[2][1], pa[3][1], qa[0][1], qa[1][1], qa[2][1], qa[3][1], self.row_y, self.rmax)
                if (cx is not None and cx >= mass - 1) or (cy is not None and cy >= mass - 1):
                    continue
                if cx is None and cy is None:
                    return False
                dx = mass - cx if cx is not None else 1e18
                dy = mass - cy if cy is not None else 1e18
                gaps, span = (gx, spx) if dx <= dy else (gy, spy)
                add = min(dx, dy) / (span[1] - span[0])
                for k in range(span[0], span[1]):
                    gaps[k] += add
                    gaps[k] = gaps[len(gaps) - 1 - k] = max(gaps[k], gaps[len(gaps) - 1 - k])
                self.col_x, self.row_y = place(gx, self.cmax), place(gy, self.rmax)
                changed = True
            if not changed:
                return True
        return True

    def open(self) -> list:
        out = []
        for i, n in enumerate(self.p.nodes):
            if n.level != P.GROUND:
                continue
            if n.role == P.BASE:
                out.append(self.base(n.team))
                continue
            h = self.node_half(i)
            x, y = self.at(n.col, n.row)
            out.append((x - h, y - h, x + h, y + h))
        for ei, e in enumerate(self.p.edges):
            h = self.width(e.kind) * 0.5
            path = self.routes[ei]
            for a, b in zip(path, path[1:]):
                ax, ay = self.at(*a)
                bx, by = self.at(*b)
                out.append((min(ax, bx) - h, min(ay, by) - h, max(ax, bx) + h, max(ay, by) + h))
        return out


def smallest_pitch(p: P.Plan, pf: P.Profile, style: str) -> tuple[float, float]:
    """BuildPlannedTry's smallest pitch and the row/column aspect."""
    cols = max(1, max(abs(n.col) for n in p.nodes))
    rows = max(1, max(abs(n.row) for n in p.nodes))
    aspect = min(max(1.15 * cols / rows, 0.6), 1.35) * (FIELD_ROW_STRETCH if style == "open" and pf.team >= 3 else 1.0)
    street = STREET * WAY_SCALE[style]
    rooms = any(n.level == P.UPPER and n.team == 0 for n in p.nodes)
    smallest = street if not rooms else max(street + MASS_MIN[style], 2 * ROOM_HALF + street)
    return smallest / min(1.0, aspect), aspect


def ways_share(p: P.Plan, pf: P.Profile, style: str) -> float | None:
    """The plan's ways at the smallest pitch over the area budget; None when no pitch can separate
    two of its parts (Fit fails)."""
    routes = P.embed(p)
    if routes is None:
        return None
    lo, aspect = smallest_pitch(p, pf, style)
    g = Grid(p, routes, style, lo, lo * aspect)
    if not g.fit():
        return None
    return union_area(g.open()) / target_cm2(pf.team)


# ---- Open fields (FieldRocks, FieldArea, the Envelope of BuildPlannedTry) ----

FIELD_EDGE, FIELD_ASPECT, FIELD_DEPTH_MOST, FIELD_SCREEN, FIELD_ROCK_SIDE, FIELD_STEPS = 150.0, 1.25, 1.2, 80.0, 340.0, 12
FIELD_POWERS, FIELD_RING_MOST, FIELD_LATTICE_MOST = (2.0, 3.0, 5.0, 12.0), 1600.0, 280.0
# Cell of the field raster, cm: the C++ unites rectangles exactly; the lab paints them.
FIELD_CELL = 25.0


def field_envelope(open_rects: list, power: float):
    pts = [(abs(x), abs(y)) for r in open_rects for x in (r[0] - FIELD_EDGE, r[2] + FIELD_EDGE)
           for y in (r[1] - FIELD_EDGE, r[3] + FIELD_EDGE)]
    deepest, widest = max(y for _, y in pts), max(x for x, _ in pts)
    best, depth = None, deepest * 1.02
    while depth <= deepest * FIELD_DEPTH_MOST:
        width = max(widest, depth / FIELD_ASPECT)
        for x, y in pts:
            width = max(width, x / (1 - (y / depth) ** power) ** (1.0 / power))
        half = (width, max(depth, width / FIELD_ASPECT))
        if best is None or half[0] * half[1] < best[0] * best[1]:
            best = half
        depth += deepest * 0.02
    return -(-best[0] // 50) * 50, -(-best[1] // 50) * 50


def _outline(x: float, y: float, hx: float, hy: float, power: float) -> float:
    return ((abs(x) / hx) ** power + (abs(y) / hy) ** power) ** (1.0 / power)


def field_area(g: Grid, open_rects: list, rooms: list, power: float, ring: float, lattice: float) -> float:
    """FieldArea: the ground of both halves inside the envelope less the rooms' blocks, the ring and
    screen round the base court, the outcrops and the steps outside the outline."""
    from PIL import Image, ImageChops, ImageDraw
    hx, hy = field_envelope(open_rects, power)
    w, h = int(round(2 * hx / FIELD_CELL)), int(round(hy / FIELD_CELL))

    def box(r):  # lower half, x right, y up from -hy: image row 0 at y = 0
        return [(r[0] + hx) / FIELD_CELL, -r[3] / FIELD_CELL, (r[2] + hx) / FIELD_CELL - 1e-6, -r[1] / FIELD_CELL - 1e-6]

    def layer(rects):
        img = Image.new("1", (w, h), 0)
        d = ImageDraw.Draw(img)
        for r in rects:
            if r[2] > r[0] and r[3] > r[1]:
                d.rectangle(box(r), fill=1)
        return img
    ground, under = layer(open_rects), layer(rooms)
    under = ImageChops.subtract(under, ground)                # kind 2: rooms' blocks
    court = g.base(0)
    ring_min, ring_max = (court[0] - ring, -hy), (court[2] + ring, court[3] + FIELD_SCREEN)
    mass = ImageChops.invert(ImageChops.logical_or(ground, under))
    ring_box = layer([(ring_min[0], ring_min[1], ring_max[0], ring_max[1])])
    closed = ImageChops.logical_or(under, ImageChops.logical_and(ring_box, mass))
    rocks = []

    def meets(a, b):
        return a[0] < b[2] and a[2] > b[0] and a[1] < b[3] and a[3] > b[1]
    ring_rect = (ring_min[0], ring_min[1], ring_max[0], ring_max[1])
    x = -(-(-hx) // lattice) * lattice
    while x <= hx:
        y = -(-(-hy) // lattice) * lattice
        while y <= 0:
            hsh = P.hash_combine(int(round(x)) & P.M32, int(round(y)) & P.M32)
            half = FIELD_ROCK_SIDE * 0.5 * (0.7 + 0.3 * (hsh % 1000) / 999.0)
            q = (x - half, y - half, x + half, y + half)
            if (q[0] >= -hx and q[2] <= hx and q[1] >= -hy and q[3] <= 0 and not meets(q, ring_rect)
                    and not any(meets(q, o) for o in open_rects) and not any(meets(q, o) for o in rooms)
                    and all(_outline(cx, cy, hx, hy, power) <= 1 for cx, cy in ((q[0], q[1]), (q[2], q[3]), (q[0], q[3]), (q[2], q[1])))):
                if hsh % 2 == 0:
                    fin = (half, FIELD_SCREEN * 0.5) if (hsh // 2) % 2 else (FIELD_SCREEN * 0.5, half)
                    rocks.append((x - fin[0], y - fin[1], x + fin[0], y + fin[1]))
                else:
                    rocks.append(q)
            y += lattice
        x += lattice
    for k in range(FIELD_STEPS):
        y0, y1 = -hy + hy * k / FIELD_STEPS, -hy + hy * (k + 1) / FIELD_STEPS
        sx = hx * max(0.0, 1 - (abs(y1) / hy) ** power) ** (1.0 / power)
        if hx - sx < 50:
            continue
        rocks += [(sx, y0, hx, y1), (-hx, y0, -sx, y1)]
    closed = ImageChops.logical_or(closed, layer(rocks))
    return 4 * hx * hy - 2 * closed.convert("L").histogram()[255] * FIELD_CELL ** 2


def field_share(p: P.Plan, pf: P.Profile) -> float | None:
    """The smallest field the builder can make of the plan at its smallest pitch, over the budget:
    the widest ring and densest lattice, the best outline power. None when Fit fails."""
    routes = P.embed(p)
    if routes is None:
        return None
    lo, aspect = smallest_pitch(p, pf, "open")
    g = Grid(p, routes, "open", lo, lo * aspect)
    if not g.fit():
        return None
    open_rects = g.open()
    rooms = []
    for i, n in enumerate(p.nodes):
        if n.level != P.UPPER or n.team != 0:
            continue
        west = east = None
        for e in p.edges:
            if e.kind == P.CLIMB and i in (e.a, e.b):
                other = e.b if e.a == i else e.a
                if p.nodes[other].col < n.col:
                    west = other
                else:
                    east = other
        if west is None or east is None:
            continue
        x0 = g.at(p.nodes[west].col, p.nodes[west].row)[0] + g.node_half(west)
        x1 = g.at(p.nodes[east].col, p.nodes[east].row)[0] - g.node_half(east)
        y = g.at(n.col, n.row)[1]
        rooms.append((x0, y - ROOM_HALF, x1, y + ROOM_HALF))
    area = min(field_area(g, open_rects, rooms, pw, FIELD_RING_MOST, FIELD_LATTICE_MOST) for pw in FIELD_POWERS)
    return area / target_cm2(pf.team)


def fits(p: P.Plan, pf: P.Profile, style: str) -> str:
    """Empty when the builder can lay the plan inside the budget, else why not: the ways alone for
    corridors and yards, the smallest field for open ground."""
    share = field_share(p, pf) if style == "open" else ways_share(p, pf, style)
    if share is None:
        return "ways share a grid cell"
    if share > BUDGET_SLACK:
        return "field above budget" if style == "open" else "ways above budget"
    return ""
