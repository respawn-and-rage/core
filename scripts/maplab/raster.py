"""One measurement for radars and plans: a walkable mask at GRID x GRID cells, read with PIL.

Plans are drawn as a radar would show them: streets, covered passages and alleys at their widths
along the embedded routes, base courts and the held middle as squares, everything else void.
The same shape traits are then read from the plan's mask and from every reference radar.
"""
from __future__ import annotations

import math

from PIL import Image, ImageDraw, ImageFilter

from . import plan as P

GRID = 150
FRAME_MARGIN = 0.06          # share of the frame left empty on each side, as on a radar
MARGIN_M = 6.0               # metres of void beyond the outermost route
WIDTH_M = {P.STREET: 6.0, P.COVERED: 3.5, P.ALLEY: 2.5}
BASE_COURT_M, MID_COURT_M, PLAZA_M = 10.0, 8.0, 14.0


def shape_traits(mask: Image.Image) -> dict:
    """Scale-free shape of a walkable mask ('L', 255 floor, 0 void)."""
    area = mask.histogram()[255]
    if area == 0:
        return {}
    x0, y0, x1, y1 = mask.getbbox()
    bw, bh = x1 - x0, y1 - y0
    # Outline cells: floor that one 3x3 erosion removes.
    eroded = mask.filter(ImageFilter.MinFilter(3))
    edge = area - eroded.histogram()[255]
    # Blocks: void not reachable from outside the layout.
    padded = Image.new("L", (mask.size[0] + 2, mask.size[1] + 2), 0)
    padded.paste(mask, (1, 1))
    ImageDraw.floodfill(padded, (0, 0), 128)
    holes = padded.histogram()[0]
    # Chessboard distance to the void by repeated erosion: counts[k] = floor cells deeper than k.
    counts = [area]
    cur = mask
    while counts[-1] > 0 and len(counts) < GRID:
        cur = cur.filter(ImageFilter.MinFilter(3))
        counts.append(cur.histogram()[255])
    depth = next(k for k, c in enumerate(counts) if c <= area / 2)
    depth = max(1, depth)
    deep = counts[2 * depth - 1] if 2 * depth - 1 < len(counts) else 0
    return {
        "walk_share_bbox": area / (bw * bh),
        "aspect": max(bw, bh) / max(1, min(bw, bh)),
        "compactness": 4 * math.pi * area / max(1, edge) ** 2,
        "block_share": holes / (area + holes),
        "median_width_rel": 2 * depth / math.sqrt(area),
        "open_share": deep / area,
        "_area": area,
    }


def mask_from_cells(walk: list[int], size: int = GRID) -> Image.Image:
    img = Image.new("L", (size, size), 0)
    img.putdata([255 if v else 0 for v in walk])
    return img


# The Planned builder's district style per lab template (ERPlannedTown.cpp StyleFor): corridor
# networks, buildings in yards, or one open field of rocks.
STYLE = {"Town": "corridors", "Alleys": "corridors", "Ruins": "corridors",
         "CentralBuilding": "yards", "Village": "yards", "FireTraining": "yards", "Rocky": "open"}
# Column pitch of the Planned builder in metres by style and team size, read from the `Planned`
# test's drawings (arena width over twice the outermost column plus one); `map-lab.py calibrate`
# prints it again. Open fields solve their own pitch from the area budget (OpenField).
PLANNED_PITCH_M = {
    "corridors": {1: 11.1, 2: 9.9, 3: 10.9, 4: 11.9, 8: 11.5, 16: 21.6},
    "yards": {1: 7.4, 2: 7.3, 3: 8.4, 4: 10.6, 8: 14.9, 16: 22.3},
}
# Shops the builder opens off each side of a way, drawn as a band this deep in metres; fitted by
# `map-lab.py calibrate` so the enclosed and walkable shares match the builds.
PLANNED_SHOP_M = {
    "corridors": {1: 1.0, 2: 3.0, 3: 4.0, 4: 7.0, 8: 11.0, 16: 13.0},
    "yards": {1: 0.0, 2: 0.0, 3: 0.0, 4: 2.0, 8: 0.0, 16: 0.0},
}
# Rows of the yards style come out this much further apart than the nominal Aspect gives: Fit widens
# the row gaps that hold the yards' buildings (fitted from the drawings, arena depth over width).
ROW_SPREAD = {"yards": 1.12}
# Ways of the yards style are this share of the corridor widths (FPlannedStyle::WayScale).
WAY_SCALE = {"corridors": 1.0, "yards": 0.75, "open": 1.0}
# Open fields (FieldRocks, Envelope in BuildPlannedTry): ground FIELD_EDGE_M clear of every way, an
# ellipse at most FIELD_ASPECT longer than wide, rows FIELD_ROW_STRETCH further apart from 3v3 up, a
# rock ring FIELD_RING_M round the sides and back of each base court.
FIELD_EDGE_M, FIELD_ASPECT, FIELD_ROW_STRETCH, FIELD_RING_M, FIELD_DEPTH_MOST = 1.5, 1.25, 1.4, 4.0, 1.2
# Base court (FPlannedGrid::Base): this wide, from this far behind the base node to the street.
BASE_COURT_HALF_M, BASE_MARGIN_M = 6.5, 9.0


def _by_team(table: dict, team: int) -> float:
    """A per-team-size table, linear between the sizes it holds."""
    keys = sorted(table)
    team = min(max(team, keys[0]), keys[-1])
    hi = next(k for k in keys if k >= team)
    lo = max(k for k in keys if k <= team)
    if hi == lo:
        return table[lo]
    f = (team - lo) / (hi - lo)
    return table[lo] * (1 - f) + table[hi] * f


def planned_pitch(team: int, style: str = "corridors") -> float:
    return _by_team(PLANNED_PITCH_M.get(style, PLANNED_PITCH_M["corridors"]), team)


def _field(points: list):
    """Half extents (m) of the smallest ellipse holding `points` (|x|,|y| in m) within the aspect
    cap, as BuildPlannedTry's Envelope, and the field area net of the base rings."""
    deepest = max(y for _, y in points)
    widest = max(x for x, _ in points)
    best = None
    depth = deepest * 1.02
    while depth <= deepest * FIELD_DEPTH_MOST + 1e-9:
        width = max(widest, depth / FIELD_ASPECT)
        for x, y in points:
            width = max(width, x / math.sqrt(max(1e-6, 1 - (y / depth) ** 2)))
        half = (width, max(depth, width / FIELD_ASPECT))
        if best is None or half[0] * half[1] < best[0] * best[1]:
            best = half
        depth += deepest * 0.02
    return best


class PlanRaster:
    """A plan drawn at radar resolution, with its scale and its two base positions in cells.

    Grammar 2 is drawn on the Planned builder's grid (BuildPlannedTry) in the template's style: a
    column pitch from PLANNED_PITCH_M and rows Aspect times as far apart, Aspect = clamp(1.15
    Cols/Rows, 0.6, 1.35) over the plan's outermost column and row. Corridors and yards draw the ways
    with their shops as a PLANNED_SHOP_M band, yards with every block they enclose; open fields draw the round field holding every way,
    less the rock rings round the base courts, at the pitch whose field holds the area budget.
    Grammar 1 keeps the profile's nominal 5 m steps and draws no shops."""

    def __init__(self, p: P.Plan, pf: P.Profile, size: int = GRID, pitch_m: float | None = None,
                 shop_m: float | None = None, style: str = "corridors"):
        self.style = style
        self.routes = P.embed(p) or [[] for _ in p.edges]
        scale_way = WAY_SCALE.get(style, 1.0)
        if pf.grammar >= 2:
            cols = max(1, max(abs(n.col) for n in p.nodes))
            rows = max(1, max(abs(n.row) for n in p.nodes))
            aspect = min(max(1.15 * cols / rows, 0.6), 1.35)
            if style == "open" and pf.team >= 3:
                aspect *= FIELD_ROW_STRETCH
            self.col_m = pitch_m or (self._open_pitch(p, pf, aspect) if style == "open" else planned_pitch(pf.team, style))
            self.row_m = self.col_m * aspect * ROW_SPREAD.get(style, 1.0)
        else:
            self.col_m = 5.0 * pf.half_width_steps / max(1, pf.columns)
            self.row_m = 5.0 * pf.half_depth_steps / max(1, pf.rows)
        self.field = self._field_half(p, pf) if style == "open" and pf.grammar >= 2 else None
        ext_x = 2 * pf.columns * self.col_m + 2 * MARGIN_M
        ext_y = 2 * pf.rows * self.row_m + 2 * MARGIN_M
        if self.field:
            ext_x, ext_y = max(ext_x, 2 * self.field[0]), max(ext_y, 2 * self.field[1])
        self.scale = size * (1 - 2 * FRAME_MARGIN) / max(ext_x, ext_y)  # cells per metre
        self.size = size
        self.mask = Image.new("L", (size, size), 0)
        d = ImageDraw.Draw(self.mask)
        shop = 0.0
        if pf.grammar >= 2 and style != "open":
            shop = _by_team(PLANNED_SHOP_M.get(style, PLANNED_SHOP_M["corridors"]), pf.team) if shop_m is None else shop_m
        for i, e in enumerate(p.edges):
            if not p.on_ground(e) or not p.walkable(e) or not self.routes[i]:
                continue
            way = WIDTH_M[e.kind] * scale_way
            w = max(1.0, way * self.scale)
            pts = [self.xy(c, r) for c, r in self.routes[i]]
            if shop:
                d.line(pts, fill=255, width=int(round((way + 2 * shop) * self.scale)))
            d.line(pts, fill=255, width=int(round(w)), joint="curve")
            for x, y in (pts[0], pts[-1]):
                d.ellipse([x - w / 2, y - w / 2, x + w / 2, y + w / 2], fill=255)
        for n in p.nodes:
            if n.level != P.GROUND:
                continue
            side = {P.BASE: BASE_COURT_M, P.MID: MID_COURT_M, P.PLAZA: PLAZA_M}.get(n.role, 0)
            if side:
                x, y = self.xy(n.col, n.row)
                h = side * self.scale / 2
                d.rectangle([x - h, y - h, x + h, y + h], fill=255)
        if self.field:
            self._draw_field(p)
        elif style == "yards" and pf.grammar >= 2:
            # Every block between ways opens onto them (BlockShops): what the ways enclose is floor.
            padded = Image.new("L", (size + 2, size + 2), 0)
            padded.paste(self.mask, (1, 1))
            ImageDraw.floodfill(padded, (0, 0), 128)
            self.mask = padded.crop((1, 1, size + 1, size + 1)).point(lambda v: 0 if v == 128 else 255)
        a, b = p.base(0), p.base(1)
        self.t = self.xy(p.nodes[a].col, p.nodes[a].row)
        self.ct = self.xy(p.nodes[b].col, p.nodes[b].row)
        # On the plan's nominal 5 m steps, the scale of its walk lengths (stats direct_m).
        ncol, nrow = 5.0 * pf.half_width_steps / max(1, pf.columns), 5.0 * pf.half_depth_steps / max(1, pf.rows)
        self.straight_m = math.dist((p.nodes[a].col * ncol, p.nodes[a].row * nrow),
                                    (p.nodes[b].col * ncol, p.nodes[b].row * nrow))

    def xy(self, col: float, row: float):
        return (self.size / 2 + col * self.col_m * self.scale, self.size / 2 - row * self.row_m * self.scale)

    # ---- Open fields ----

    def _points(self, p: P.Plan) -> list:
        """|x|,|y| in metres of every way and court corner, FIELD_EDGE_M out."""
        pts = []
        for i, e in enumerate(p.edges):
            if not p.on_ground(e) or not p.walkable(e) or not self.routes[i]:
                continue
            h = WIDTH_M[e.kind] / 2 + FIELD_EDGE_M
            for c, r in self.routes[i]:
                pts.append((abs(c * self.col_m) + h, abs(r * self.row_m) + h))
        for n in p.nodes:
            if n.level == P.GROUND and n.role == P.BASE:
                pts.append((abs(n.col * self.col_m) + BASE_COURT_HALF_M + FIELD_EDGE_M,
                            abs(n.row * self.row_m) + BASE_MARGIN_M + FIELD_EDGE_M))
        return pts

    def _field_half(self, p: P.Plan, pf: P.Profile):
        return _field(self._points(p))

    def _open_pitch(self, p: P.Plan, pf: P.Profile, aspect: float) -> float:
        """The column pitch whose field (ellipse less the two base rings) holds the area budget."""
        target = max(2000.0, pf.team * 2000.0 * P.AREA_DENSITY["Town"])
        # Never below the builder's smallest pitch: one street between grid lines.
        lo, hi = WIDTH_M[P.STREET] / min(1.0, aspect), 60.0
        for _ in range(30):
            mid = (lo + hi) / 2
            self.col_m, self.row_m = mid, mid * aspect
            hx, hy = _field(self._points(p))
            # Each ring: the court's width plus the ring, from the court's front to the outline, less the court.
            front = min(abs(n.row) * self.row_m for n in p.nodes if n.level == P.GROUND and n.role == P.BASE)
            front -= WIDTH_M[P.STREET] / 2
            ring = 2 * (2 * (BASE_COURT_HALF_M + FIELD_RING_M) * max(0.0, hy - front)
                        - 2 * BASE_COURT_HALF_M * (BASE_MARGIN_M + WIDTH_M[P.STREET] / 2))
            if math.pi * hx * hy - ring > target:
                hi = mid
            else:
                lo = mid
        return (lo + hi) / 2

    def _draw_field(self, p: P.Plan):
        """The field: the ellipse, and the ways and courts already drawn; the rock rings round the
        sides and back of each base court leave only those ways."""
        hx, hy = self.field
        c = self.size / 2
        field = Image.new("L", self.mask.size, 0)
        d = ImageDraw.Draw(field)
        d.ellipse([c - hx * self.scale, c - hy * self.scale, c + hx * self.scale, c + hy * self.scale], fill=255)
        ring = Image.new("L", self.mask.size, 0)
        dr = ImageDraw.Draw(ring)
        for n in p.nodes:
            if n.level != P.GROUND or n.role != P.BASE:
                continue
            x, y = self.xy(n.col, n.row)
            back = 1 if n.row < 0 else -1  # image y grows away from the axis on the alpha side
            x0, x1 = x - (BASE_COURT_HALF_M + FIELD_RING_M) * self.scale, x + (BASE_COURT_HALF_M + FIELD_RING_M) * self.scale
            near = y - back * 0.5 * WIDTH_M[P.STREET] * self.scale
            far = c + back * hy * self.scale
            dr.rectangle([x0, min(near, far), x1, max(near, far)], fill=255)
        # Floor: the field outside the rings, and every drawn way and court.
        from PIL import ImageChops
        outside = ImageChops.subtract(field, ring)
        self.mask = ImageChops.lighter(self.mask, outside)


def plan_traits(p: P.Plan, pf: P.Profile, s: dict, style: str = "corridors") -> dict:
    """The reference traits, read from a plan: shape from its raster, ways and walk from its graph."""
    r = PlanRaster(p, pf, style=style)
    t = shape_traits(r.mask)
    area = t.pop("_area", 1)
    t["ways"] = s["disjoint_paths"]
    t["route_tortuosity"] = s["direct_m"] / max(1.0, r.straight_m)
    t["spawn_span_rel"] = math.dist(r.t, r.ct) / math.sqrt(area)
    return t


# A solid blocks a standing player when it rises from the floor past chest height.
STAND_BLOCK_CM = (60.0, 150.0)
SUPERSAMPLE = 4


def _rect(cx, cy, hx, hy, yaw_deg):
    a = math.radians(yaw_deg)
    ca, sa = math.cos(a), math.sin(a)
    return [(cx + x * ca - y * sa, cy + x * sa + y * ca) for x, y in ((-hx, -hy), (hx, -hy), (hx, hy), (-hx, hy))]


def realized_mask(drawing: dict, size: int = GRID) -> tuple[Image.Image, tuple, tuple]:
    """Mask of a built layout from the Planned test's drawing data: the arena floor minus every fixed
    box that stands from the floor past chest height, drawn SUPERSAMPLE times finer and read as a
    radar is (radar.as_radar). Wall panels are left out: a radar draws them as faint lines over the
    floor, and its threshold keeps them as floor."""
    from .radar import as_radar
    fine = size * SUPERSAMPLE
    ax, ay = drawing["arena"][0], drawing["arena"][1]
    scale = fine * (1 - 2 * FRAME_MARGIN) / max(ax, ay)

    def px(x, y):
        return (fine / 2 + x * scale, fine / 2 - y * scale)

    m = Image.new("L", (fine, fine), 0)
    d = ImageDraw.Draw(m)
    d.polygon([px(x, y) for x, y in _rect(0, 0, ax / 2, ay / 2, 0)], fill=255)
    lo, hi = STAND_BLOCK_CM
    for f in drawing["fixed"]:
        (cx, cy, cz), (sx, sy, sz) = f["c"], f["s"]
        if cz - sz / 2 <= lo and cz + sz / 2 >= hi:
            d.polygon([px(x, y) for x, y in _rect(cx, cy, sx / 2, sy / 2, f["yaw"])], fill=0)
    starts = drawing["starts"]
    half = len(starts) // 2
    t = tuple(sum(px(s[0], s[1])[k] for s in starts[:half]) / half / SUPERSAMPLE for k in range(2))
    ct = tuple(sum(px(s[0], s[1])[k] for s in starts[half:]) / (len(starts) - half) / SUPERSAMPLE for k in range(2))
    return as_radar(m), t, ct
