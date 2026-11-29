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


# Column pitch of the Planned builder in metres by team size, read from the `Planned` test's drawings
# (arena width over twice the outermost column plus one); `map-lab.py calibrate` prints it again.
PLANNED_PITCH_M = {1: 11.1, 2: 9.9, 3: 10.9, 4: 11.9, 8: 11.5, 16: 21.6}
# Shops the builder opens off each side of a street, alley or covered passage, drawn as a band this
# deep in metres; fitted by `map-lab.py calibrate` so the enclosed and walkable shares match the builds.
PLANNED_SHOP_M = {1: 1.0, 2: 3.0, 3: 4.0, 4: 7.0, 8: 9.0, 16: 10.0}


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


def planned_pitch(team: int) -> float:
    return _by_team(PLANNED_PITCH_M, team)


class PlanRaster:
    """A plan drawn at radar resolution, with its scale and its two base positions in cells.

    Grammar 2 is drawn on the Planned builder's grid (BuildPlannedTry): a column pitch from
    PLANNED_PITCH_M and rows Aspect times as far apart, Aspect = clamp(1.15 Cols/Rows, 0.6, 1.35) over
    the plan's outermost column and row, with its shops as a PLANNED_SHOP_M band along each way.
    Grammar 1 keeps the profile's nominal 5 m steps and draws no shops."""

    def __init__(self, p: P.Plan, pf: P.Profile, size: int = GRID, pitch_m: float | None = None,
                 shop_m: float | None = None):
        if pf.grammar >= 2:
            cols = max(1, max(abs(n.col) for n in p.nodes))
            rows = max(1, max(abs(n.row) for n in p.nodes))
            self.col_m = pitch_m or planned_pitch(pf.team)
            self.row_m = self.col_m * min(max(1.15 * cols / rows, 0.6), 1.35)
        else:
            self.col_m = 5.0 * pf.half_width_steps / max(1, pf.columns)
            self.row_m = 5.0 * pf.half_depth_steps / max(1, pf.rows)
        ext_x = 2 * pf.columns * self.col_m + 2 * MARGIN_M
        ext_y = 2 * pf.rows * self.row_m + 2 * MARGIN_M
        self.scale = size * (1 - 2 * FRAME_MARGIN) / max(ext_x, ext_y)  # cells per metre
        self.size = size
        self.mask = Image.new("L", (size, size), 0)
        self.routes = P.embed(p) or [[] for _ in p.edges]
        d = ImageDraw.Draw(self.mask)
        shop = (_by_team(PLANNED_SHOP_M, pf.team) if shop_m is None else shop_m) if pf.grammar >= 2 else 0.0
        for i, e in enumerate(p.edges):
            if not p.on_ground(e) or not p.walkable(e) or not self.routes[i]:
                continue
            w = max(1.0, WIDTH_M[e.kind] * self.scale)
            pts = [self.xy(c, r) for c, r in self.routes[i]]
            if shop:
                d.line(pts, fill=255, width=int(round((WIDTH_M[e.kind] + 2 * shop) * self.scale)))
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
        a, b = p.base(0), p.base(1)
        self.t = self.xy(p.nodes[a].col, p.nodes[a].row)
        self.ct = self.xy(p.nodes[b].col, p.nodes[b].row)
        # On the plan's nominal 5 m steps, the scale of its walk lengths (stats direct_m).
        ncol, nrow = 5.0 * pf.half_width_steps / max(1, pf.columns), 5.0 * pf.half_depth_steps / max(1, pf.rows)
        self.straight_m = math.dist((p.nodes[a].col * ncol, p.nodes[a].row * nrow),
                                    (p.nodes[b].col * ncol, p.nodes[b].row * nrow))

    def xy(self, col: float, row: float):
        return (self.size / 2 + col * self.col_m * self.scale, self.size / 2 - row * self.row_m * self.scale)


def plan_traits(p: P.Plan, pf: P.Profile, s: dict) -> dict:
    """The reference traits, read from a plan: shape from its raster, ways and walk from its graph."""
    r = PlanRaster(p, pf)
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
