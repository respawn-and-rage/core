"""Tactical plan model, grammar and hard rules: a faithful port of Source/fdm/ERTacticalPlan.cpp.

The port reproduces the C++ generator bit for bit (same integer RNG, same rule order, same
unstable sort), so a plan made here for a seed equals the plan the game makes. Parity is checked
by `map-lab.py parity` against the tables EclipseRecoil.Maps.TacticalPlan.Constraints writes.
Plans read and write the JSON of ERTacticalPlan::ToJson.
"""
from __future__ import annotations

import heapq
import json
import math
import struct

M32 = 0xFFFFFFFF
NONE = -1

ROLES = ("base", "exit", "lane", "mid", "choke", "vantage", "connector", "plaza")
BASE, EXIT, LANE, MID, CHOKE, VANTAGE, CONNECTOR, PLAZA = range(8)
LEVELS = ("low", "ground", "upper")
LOW, GROUND, UPPER = range(3)
KINDS = ("street", "covered", "alley", "climb", "breach", "overlook")
STREET, COVERED, ALLEY, CLIMB, BREACH, OVERLOOK = range(6)
BANDS = ("close", "mid", "long")
CLOSE, MIDBAND, LONG = range(3)
HALF_TURN, MIRROR = "half_turn", "mirror"

MAX_ROWS, MAX_COLUMNS = 8, 4
MAX_COLUMNS_V2 = 8      # grammar 2 halves the column pitch...
FINE_GRID_MAX_TEAM = 12  # ...up to this team size (Planned Town's 240 m arena cap beyond it)
STEP_CM, UPPER_CM = 500.0, 350.0


def f32(x: float) -> float:
    return struct.unpack("f", struct.pack("f", x))[0]


def tdiv(a: int, b: int) -> int:
    """C++ integer division: truncates toward zero."""
    q = abs(a) // abs(b)
    return q if (a >= 0) == (b > 0) else -q


def hash_combine(a: int, c: int) -> int:
    """UE HashCombine (Bob Jenkins mix); stable across engine versions."""
    b = 0x9E3779B9
    a = (a + b) & M32
    a = (a - b) & M32; a = (a - c) & M32; a ^= c >> 13
    b = (b - c) & M32; b = (b - a) & M32; b ^= (a << 8) & M32
    c = (c - a) & M32; c = (c - b) & M32; c ^= b >> 13
    a = (a - b) & M32; a = (a - c) & M32; a ^= c >> 12
    b = (b - c) & M32; b = (b - a) & M32; b ^= (a << 16) & M32
    c = (c - a) & M32; c = (c - b) & M32; c ^= b >> 5
    a = (a - b) & M32; a = (a - c) & M32; a ^= c >> 3
    b = (b - c) & M32; b = (b - a) & M32; b ^= (a << 10) & M32
    c = (c - a) & M32; c = (c - b) & M32; c ^= b >> 15
    return c


def hash_combine_fast(a: int, b: int) -> int:
    return a ^ ((b + 0x9E3779B9 + ((a << 6) & M32) + (a >> 2)) & M32)


def mix(h: int, v: int) -> int:
    return hash_combine_fast(h, (v * 0x9E3779B1 + 0x7F4A7C15) & M32)


def ue_sort(items: list, less) -> None:
    """UE Algo::IntroSort: selection sort up to 8 items, else middle-pivot quicksort. Unstable,
    so ties land where the engine puts them."""
    n = len(items)
    if n < 2:
        return
    stack = [None] * 32
    stack[0] = (0, n - 1, int(f32(math.log(f32(n)) * 2.0)))
    sp = 0
    while sp >= 0:
        lo, hi, depth = stack[sp]
        while True:
            count = hi - lo + 1
            if depth == 0:
                raise RuntimeError("heap sort fallback not ported")
            if count <= 8:
                while hi > lo:
                    m = lo
                    for it in range(lo + 1, hi + 1):
                        if less(items[m], items[it]):
                            m = it
                    items[m], items[hi] = items[hi], items[m]
                    hi -= 1
                break
            mid = lo + count // 2
            items[mid], items[lo] = items[lo], items[mid]
            imin, imax = lo, hi + 1
            while True:
                imin += 1
                while imin <= hi and not less(items[lo], items[imin]):
                    imin += 1
                imax -= 1
                while imax > lo and not less(items[imax], items[lo]):
                    imax -= 1
                if imin > imax:
                    break
                items[imin], items[imax] = items[imax], items[imin]
            items[lo], items[imax] = items[imax], items[lo]
            depth -= 1
            if imax - 1 - lo >= hi - imin:
                if lo + 1 < imax:
                    stack[sp] = (lo, imax - 1, depth); sp += 1
                if hi > imin:
                    lo = imin
                    continue
            else:
                if hi > imin:
                    stack[sp] = (imin, hi, depth); sp += 1
                if lo + 1 < imax:
                    hi = imax - 1
                    continue
            break
        sp -= 1


class Rng:
    """FPlanRng: xorshift32. Plan choices never depend on floating point."""
    __slots__ = ("state",)

    def __init__(self, seed: int):
        self.state = seed & M32 or 0x9E3779B9

    def next(self) -> int:
        s = self.state
        s ^= (s << 13) & M32
        s ^= s >> 17
        s ^= (s << 5) & M32
        self.state = s
        return s

    def below(self, n: int) -> int:
        return self.next() % n if n > 0 else 0

    def chance(self, num: int, den: int) -> bool:
        return self.below(den) < num

    def pick(self, items: list):
        return items[self.below(len(items))]


class Node:
    __slots__ = ("role", "level", "col", "row", "team", "mate")

    def __init__(self, role=LANE, level=GROUND, col=0, row=0, team=NONE, mate=NONE):
        self.role, self.level, self.col, self.row, self.team, self.mate = role, level, col, row, team, mate

    def copy(self) -> "Node":
        return Node(self.role, self.level, self.col, self.row, self.team, self.mate)


class Edge:
    __slots__ = ("a", "b", "kind", "band", "steps")

    def __init__(self, a=NONE, b=NONE, kind=STREET, band=MIDBAND, steps=1):
        self.a, self.b, self.kind, self.band, self.steps = a, b, kind, band, steps

    def copy(self) -> "Edge":
        return Edge(self.a, self.b, self.kind, self.band, self.steps)


class Profile:
    def __init__(self, **kw):
        self.name = "Plan"
        self.team = 2
        self.rows, self.columns = 3, 2
        self.half_depth_steps, self.half_width_steps = 6, 5
        self.max_exits, self.max_vantages, self.max_breaches = 3, 1, 2
        self.min_rewrites, self.max_rewrites = 2, 6
        self.min_disjoint_paths = 2
        self.max_lateral_ratio = f32(1.35)
        self.require_long = False
        self.require_embedding = True
        self.attempts = 64
        self.grammar = 1
        self.max_plazas = 0
        self.__dict__.update(kw)

    def steps(self, drows: int, dcols: int) -> int:
        r, c = max(1, self.rows), max(1, self.columns)
        return (drows * self.half_depth_steps * c + dcols * self.half_width_steps * r + r * c // 2) // (r * c)

    def to_dict(self) -> dict:
        return dict(self.__dict__)


# Share of the 2000 m^2 open-ground budget per team-size unit (ERProcedural::AreaDensity).
AREA_DENSITY = {"Town": 0.7, "Ruins": 0.7}


def profile_for(archetype: str, team_size: int, grammar: int = 1) -> Profile:
    """ERTacticalPlan::ProfileFor. Grammar 2 halves the column pitch and adds plazas and
    straight lanes; grammar 1 is kept unchanged."""
    team = min(max(team_size, 1), 16)
    p = Profile(name=f"{archetype}-{team}v{team}")
    p.team = team
    # Grammar 2 is the Planned family's, a street district whatever the template (PlannedAreaM2).
    density = f32(AREA_DENSITY["Town"] if grammar >= 2 else AREA_DENSITY.get(archetype, 1.0))
    area = max(2000.0, f32(f32(team * 2000.0) * density))
    deep = math.sqrt(area * 1.25)
    wide = area / deep
    p.half_depth_steps = max(3, math.floor(deep * 0.5 / 5.0 + 0.5))
    p.half_width_steps = max(2, math.floor(wide * 0.5 / 5.0 + 0.5))
    p.rows = min(max(p.half_depth_steps * 2 // 5, 3), MAX_ROWS)
    p.columns = min(max(p.half_width_steps * 2 // 5, 2), MAX_COLUMNS)
    p.max_exits = min(min(max(3 + team // 8, 3), 4) if team >= 2 else 2, 2 * p.columns)
    p.max_vantages = 1 + team // 4
    p.max_breaches = min(max(1 + team // 4, 1), 3)
    p.min_rewrites = min(2 + team // 3, 8)
    p.max_rewrites = min(4 + team * 3 // 4, 16)
    p.require_long = p.half_depth_steps >= 8
    if grammar >= 2:
        p.grammar = 2
        if team <= FINE_GRID_MAX_TEAM:
            p.columns = min(max(p.half_width_steps * 4 // 5, 2), MAX_COLUMNS_V2)
        p.max_exits = min(p.max_exits + 1, 2 * p.columns)
        p.max_plazas = 1 + team // 6
    return p


class Plan:
    def __init__(self, symmetry=HALF_TURN):
        self.nodes: list[Node] = []
        self.edges: list[Edge] = []
        self.symmetry = symmetry
        self.seed = 0
        self.attempt = 0
        self.signature = 0
        self.rules: list[str] = []

    def copy(self) -> "Plan":
        p = Plan(self.symmetry)
        p.nodes = [n.copy() for n in self.nodes]
        p.edges = [e.copy() for e in self.edges]
        p.seed, p.attempt, p.signature, p.rules = self.seed, self.attempt, self.signature, list(self.rules)
        return p

    def find(self, col: int, row: int, level: int = GROUND) -> int:
        for i, n in enumerate(self.nodes):
            if n.col == col and n.row == row and n.level == level:
                return i
        return NONE

    def base(self, team: int) -> int:
        for i, n in enumerate(self.nodes):
            if n.role == BASE and n.team == team:
                return i
        return NONE

    @staticmethod
    def walkable(e: Edge) -> bool:
        return e.kind != BREACH and e.kind != OVERLOOK

    def on_ground(self, e: Edge) -> bool:
        return e.kind != CLIMB and e.kind != OVERLOOK and self.nodes[e.a].level == GROUND and self.nodes[e.b].level == GROUND

    def mate_edge(self, index: int) -> int:
        e = self.edges[index]
        if not (0 <= e.a < len(self.nodes) and 0 <= e.b < len(self.nodes)):
            return NONE
        a, b = self.nodes[e.a].mate, self.nodes[e.b].mate
        for i, f in enumerate(self.edges):
            if f.kind == e.kind and ((f.a == a and f.b == b) or (f.a == b and f.b == a)):
                return i
        return NONE

    # ---- JSON, as ERTacticalPlan::ToJson ----
    def to_json(self, profile: Profile, extra: dict | None = None) -> dict:
        out = {
            "profile": profile.name, "grammar": profile.grammar, "seed": self.seed, "attempt": self.attempt, "symmetry": self.symmetry,
            "signature": f"{self.signature:08x}", "rows": profile.rows, "columns": profile.columns,
            "rules": list(self.rules),
            "nodes": [{"id": i, "role": ROLES[n.role], "level": LEVELS[n.level], "col": n.col, "row": n.row,
                       "team": n.team, "mate": n.mate} for i, n in enumerate(self.nodes)],
            "edges": [{"a": e.a, "b": e.b, "kind": KINDS[e.kind], "band": BANDS[e.band], "steps": e.steps}
                      for e in self.edges],
        }
        if extra:
            out.update(extra)
        return out

    @staticmethod
    def from_json(d: dict) -> "Plan":
        p = Plan(d.get("symmetry", HALF_TURN))
        p.seed, p.attempt = d.get("seed", 0), d.get("attempt", 0)
        p.signature = int(d.get("signature", "0"), 16)
        p.rules = list(d.get("rules", []))
        for n in sorted(d["nodes"], key=lambda n: n["id"]):
            p.nodes.append(Node(ROLES.index(n["role"]), LEVELS.index(n["level"]), n["col"], n["row"], n["team"], n["mate"]))
        for e in d["edges"]:
            p.edges.append(Edge(e["a"], e["b"], KINDS.index(e["kind"]), BANDS.index(e["band"]), e["steps"]))
        return p


def is_ground(n: Node) -> bool:
    return n.level == GROUND


def is_fixed(n: Node) -> bool:
    return n.role == BASE or n.role == EXIT


def linked(p: Plan, a: int, b: int) -> bool:
    return any((e.a == a and e.b == b) or (e.a == b and e.b == a) for e in p.edges)


def link(p: Plan, a: int, b: int, kind: int) -> int:
    if a == b or not (0 <= a < len(p.nodes)) or not (0 <= b < len(p.nodes)) or linked(p, a, b):
        return NONE
    p.edges.append(Edge(a, b, kind))
    return len(p.edges) - 1


def add_node(p: Plan, role: int, col: int, row: int, level: int = GROUND) -> int:
    if p.find(col, row, level) != NONE:
        return NONE
    p.nodes.append(Node(role, level, col, row, 0 if row < 0 else NONE))
    return len(p.nodes) - 1


def axis(half: Plan, col: int) -> int:
    at = half.find(col, 0)
    if at == NONE:
        at = add_node(half, LANE, col, 0)
    if half.symmetry == HALF_TURN and col != 0 and half.find(-col, 0) == NONE:
        add_node(half, LANE, -col, 0)
    return at


def degrees(p: Plan, walkable_only: bool) -> list[int]:
    out = [0] * len(p.nodes)
    for e in p.edges:
        if not walkable_only or p.walkable(e):
            out[e.a] += 1
            out[e.b] += 1
    return out


def mirror(half: Plan) -> Plan:
    """Alpha half and axis -> whole plan."""
    p = half.copy()
    turn = half.symmetry == HALF_TURN
    for i in range(len(half.nodes)):
        n = p.nodes[i]
        if n.team == 0:
            m = n.copy()
            m.team, m.row, m.col, m.mate = 1, -n.row, (-n.col if turn else n.col), i
            n.mate = len(p.nodes)
            p.nodes.append(m)
        else:
            n.mate = half.find(-n.col, 0, n.level) if turn else i
    for e in half.edges:
        a, b = p.nodes[e.a].mate, p.nodes[e.b].mate
        if a == NONE or b == NONE:
            continue
        if not linked(p, a, b):
            m = e.copy(); m.a, m.b = a, b
            p.edges.append(m)
    return p


def _cross(o, a, b) -> int:
    return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])


def _within(p, a, b) -> bool:
    return min(a[0], b[0]) <= p[0] <= max(a[0], b[0]) and min(a[1], b[1]) <= p[1] <= max(a[1], b[1])


def _meet(a, b, c, d) -> bool:
    d1, d2, d3, d4 = _cross(c, d, a), _cross(c, d, b), _cross(a, b, c), _cross(a, b, d)
    if ((d1 > 0 > d2) or (d1 < 0 < d2)) and ((d3 > 0 > d4) or (d3 < 0 < d4)):
        return True
    return (d1 == 0 and _within(a, c, d)) or (d2 == 0 and _within(b, c, d)) or \
           (d3 == 0 and _within(c, a, b)) or (d4 == 0 and _within(d, a, b))


def cell(n: Node):
    return (n.col, n.row)


def planar_ground(p: Plan) -> bool:
    """Ground edges never cross nor run through another node. A bounding-box test skips pairs
    that cannot meet; the exact test is the engine's."""
    cells = [(n.col, n.row) for n in p.nodes]
    ground_nodes = [i for i, n in enumerate(p.nodes) if n.level == GROUND]
    segs = []
    for e in p.edges:
        if e.kind == CLIMB or e.kind == OVERLOOK or p.nodes[e.a].level != GROUND or p.nodes[e.b].level != GROUND:
            continue
        a, b = cells[e.a], cells[e.b]
        segs.append((e.a, e.b, a, b, min(a[0], b[0]), max(a[0], b[0]), min(a[1], b[1]), max(a[1], b[1])))
    for ii, (ea, eb, a, b, x0, x1, y0, y1) in enumerate(segs):
        for v in ground_nodes:
            if v == ea or v == eb:
                continue
            c = cells[v]
            if x0 <= c[0] <= x1 and y0 <= c[1] <= y1 and _cross(a, b, c) == 0:
                return False
        for fa, fb, c, d, u0, u1, w0, w1 in segs[ii + 1:]:
            if u1 < x0 or u0 > x1 or w1 < y0 or w0 > y1:
                continue  # Disjoint boxes: neither a crossing nor a shared line.
            shared = ea if (ea == fa or ea == fb) else (eb if (eb == fa or eb == fb) else NONE)
            if shared == NONE:
                if _meet(a, b, c, d):
                    return False
                continue
            sp = cells[shared]
            u = cells[eb if ea == shared else ea]
            w = cells[fb if fa == shared else fa]
            dot = (u[0] - sp[0]) * (w[0] - sp[0]) + (u[1] - sp[1]) * (w[1] - sp[1])
            if _cross(sp, u, w) == 0 and dot > 0:
                return False
    return True


def finish(p: Plan, pf: Profile) -> None:
    for e in p.edges:
        a, b = p.nodes[e.a], p.nodes[e.b]
        e.steps = max(1, pf.steps(abs(a.row - b.row), abs(a.col - b.col)))
        if e.kind == CLIMB:
            e.steps = 1
        if e.kind == STREET:
            e.band = LONG if e.steps >= 6 else (MIDBAND if e.steps >= 3 else CLOSE)
        elif e.kind == ALLEY:
            e.band = MIDBAND if e.steps >= 4 else CLOSE
        elif e.kind == OVERLOOK:
            e.band = LONG if e.steps >= 6 else MIDBAND
        else:
            e.band = CLOSE


# ---- Walk graph (ERTacticalPlan::ToGraph) and the shared graph measures of ERPlayability ----

class Graph:
    """Walkable edges of the intact map: (a, b, length_cm, ladder)."""

    def __init__(self, n: int):
        self.n = n
        self.edges: list[tuple[int, int, float, bool]] = []
        self.near: list[list[int]] = [[] for _ in range(n)]

    def add(self, a: int, b: int, length: float, ladder: bool = False) -> None:
        if a == b:
            return
        self.near[a].append(len(self.edges))
        self.near[b].append(len(self.edges))
        self.edges.append((a, b, length, ladder))


def to_graph(p: Plan) -> Graph:
    g = Graph(len(p.nodes))
    for e in p.edges:
        if p.walkable(e):
            g.add(e.a, e.b, e.steps * STEP_CM, e.kind == CLIMB)
    return g


def cheapest(g: Graph, src: list[int], dst: list[int], banned=None, want_path=False):
    """Dijkstra with the engine's tie order: (length, node) heap, strict improvement only."""
    best = [math.inf] * g.n
    parent = [NONE] * g.n
    heap = []
    for i in src:
        best[i] = 0.0
        parent[i] = i
        heapq.heappush(heap, (0.0, i))
    into = set(dst)
    while heap:
        d, v = heapq.heappop(heap)
        if d > best[v]:
            continue
        if v in into:
            path = None
            if want_path:
                path = []
                at = v
                while parent[at] != at:
                    path.append(at)
                    at = parent[at]
                path.append(at)
                path.reverse()
            return d, path
        for ei in g.near[v]:
            a, b, length, _ = g.edges[ei]
            nxt = b if a == v else a
            if banned is not None and banned[nxt]:
                continue
            nd = d + length
            if nd < best[nxt]:
                best[nxt] = nd
                parent[nxt] = v
                heapq.heappush(heap, (nd, nxt))
    return -1.0, None


def distances(g: Graph, src: int) -> list[float]:
    """Walk length from src to every node; -1 where unreachable."""
    best = [math.inf] * g.n
    best[src] = 0.0
    heap = [(0.0, src)]
    while heap:
        d, v = heapq.heappop(heap)
        if d > best[v]:
            continue
        for ei in g.near[v]:
            a, b, length, _ = g.edges[ei]
            nxt = b if a == v else a
            if d + length < best[nxt]:
                best[nxt] = d + length
                heapq.heappush(heap, (d + length, nxt))
    return [-1.0 if x == math.inf else x for x in best]


def path_length(g: Graph, src, dst) -> float:
    return cheapest(g, src, dst)[0]


def lateral_path_length(g: Graph, src, dst) -> float:
    d, direct = cheapest(g, src, dst, want_path=True)
    if d < 0:
        return -1.0
    banned = [False] * g.n
    for i in direct:
        banned[i] = i not in src and i not in dst
    return cheapest(g, src, dst, banned)[0]


def disjoint_paths(g: Graph, src, dst, limit: int = 8) -> int:
    """Vertex-disjoint paths by unit vertex capacity, as ERPlayability::DisjointPaths."""
    n = g.n
    source, sink, open_cap = 2 * n, 2 * n + 1, limit + 1
    arcs: list[list[list[int]]] = [[] for _ in range(2 * n + 2)]

    def arc(u, v, cap):
        arcs[u].append([v, cap, len(arcs[v])])
        arcs[v].append([u, 0, len(arcs[u]) - 1])

    s_set, d_set = set(src), set(dst)
    for i in range(n):
        arc(2 * i, 2 * i + 1, open_cap if (i in s_set or i in d_set) else 1)
    for a, b, _, _ in g.edges:
        arc(2 * a + 1, 2 * b, 1)
        arc(2 * b + 1, 2 * a, 1)
    for i in src:
        arc(source, 2 * i, open_cap)
    for i in dst:
        arc(2 * i + 1, sink, open_cap)
    flow = 0
    while flow < limit:
        parent = [None] * len(arcs)
        parent[source] = (source, 0)
        queue = [source]
        q = 0
        while q < len(queue) and parent[sink] is None:
            u = queue[q]; q += 1
            for k, (head, cap, _) in enumerate(arcs[u]):
                if cap > 0 and parent[head] is None:
                    parent[head] = (u, k)
                    queue.append(head)
        if parent[sink] is None:
            break
        v = sink
        while v != source:
            u, k = parent[v]
            a = arcs[u][k]
            a[1] -= 1
            arcs[v][a[2]][1] += 1
            v = u
        flow += 1
    return flow


def components(g: Graph) -> int:
    root = list(range(g.n))

    def find(x):
        while root[x] != x:
            root[x] = root[root[x]]
            x = root[x]
        return x

    for a, b, _, _ in g.edges:
        root[find(a)] = find(b)
    return len({find(i) for i in range(g.n)})


# ---- Embedding on the grid (ERTacticalPlan::Embed) ----

def embed(p: Plan):
    """Routes per edge as lists of (col,row), or None when the plan cannot be laid on the grid."""
    routes: list[list] = [[] for _ in p.edges]
    turn = p.symmetry == HALF_TURN

    def twin(q):
        return (-q[0], -q[1]) if turn else (q[0], -q[1])

    def key(a, b):
        return (a, b) if a <= b else (b, a)

    points, solid, segments = set(), set(), set()
    for n in p.nodes:
        (points if n.level == GROUND else solid).add(cell(n))
    if points & solid:
        return None

    def line(a, corner, b):
        path = [a]
        for to in (corner, b):
            sx = (to[0] > path[-1][0]) - (to[0] < path[-1][0])
            sy = (to[1] > path[-1][1]) - (to[1] < path[-1][1])
            while path[-1] != to:
                path.append((path[-1][0] + sx, path[-1][1] + sy))
        return path

    def free(path, more_points, more_segments):
        for q in path[1:-1]:
            if q in points or q in solid or q in more_points:
                return False
        for i in range(1, len(path)):
            k = key(path[i - 1], path[i])
            if k in segments or k in more_segments:
                return False
        return True

    def claim(path):
        points.update(path[1:-1])
        for i in range(1, len(path)):
            segments.add(key(path[i - 1], path[i]))

    for i, e in enumerate(p.edges):
        if not p.on_ground(e) or routes[i]:
            continue
        a, b = cell(p.nodes[e.a]), cell(p.nodes[e.b])
        sideways = p.nodes[e.a].role == BASE or p.nodes[e.b].role == BASE
        if a[0] == b[0] or a[1] == b[1]:
            corners = [a]
        elif sideways:
            corners = [(b[0], a[1]), (a[0], b[1])]
        else:
            corners = [(a[0], b[1]), (b[0], a[1])]
        m = p.mate_edge(i)
        routed = False
        for corner in corners:
            path = line(a, corner, b)
            mirrored = [twin(q) for q in path]
            if m == i:
                if mirrored[::-1] != path and mirrored != path:
                    continue
                if not free(path, set(), set()):
                    continue
                claim(path); routes[i] = path; routed = True
                break
            own = set(path[1:-1])
            own_segments = {key(path[j - 1], path[j]) for j in range(1, len(path))}
            if not free(path, set(), set()) or (m != NONE and not free(mirrored, own, own_segments)):
                continue
            claim(path); routes[i] = path
            if m != NONE:
                claim(mirrored)
                f = p.edges[m]
                if cell(p.nodes[f.a]) != mirrored[0]:
                    mirrored.reverse()
                routes[m] = mirrored
            routed = True
            break
        if not routed:
            return None
    return routes


# ---- Hard rules (ERTacticalPlan::Validate) ----

def check(p: Plan, pf: Profile, final: bool) -> str:
    n = p.nodes
    for i in range(len(n)):
        if not (0 <= n[i].mate < len(n)) or n[n[i].mate].mate != i:
            return "symmetry"
        for j in range(i + 1, len(n)):
            if n[i].col == n[j].col and n[i].row == n[j].row and n[i].level == n[j].level:
                return "overlap"
    for e in p.edges:
        a, b = n[e.a].mate, n[e.b].mate
        if not any(f.kind == e.kind and ((f.a == a and f.b == b) or (f.a == b and f.b == a)) for f in p.edges):
            return "symmetry"
    if not planar_ground(p):
        return "crossing"
    if pf.require_embedding and embed(p) is None:
        return "embedding"
    alpha, omega = p.base(0), p.base(1)
    if alpha == NONE or omega == NONE:
        return "bases"
    degree = degrees(p, True)
    if degree[alpha] < 2:
        return "exits"
    if any(d < 2 for d in degree):
        return "dead end"
    for e in p.edges:
        a, b = n[e.a], n[e.b]
        if e.kind == OVERLOOK and (is_fixed(a) or is_fixed(b)):
            return "overlook on a base exit"
        if e.kind == BREACH and (is_fixed(a) or is_fixed(b) or abs(a.row) > pf.rows - 2 or abs(b.row) > pf.rows - 2):
            return "breach near a base"
        if e.kind != OVERLOOK and ((a.role == VANTAGE and is_fixed(b)) or (b.role == VANTAGE and is_fixed(a))):
            return "vantage at a base exit"
    g = to_graph(p)
    direct = path_length(g, [alpha], [omega])
    if direct < 0:
        return "connected"
    if disjoint_paths(g, [alpha], [omega], 8) < pf.min_disjoint_paths:
        return "disjoint paths"
    lateral = lateral_path_length(g, [alpha], [omega])
    if lateral < 0 or lateral > f32(direct * pf.max_lateral_ratio):
        return "lateral ratio"
    if final:
        close = any(e.kind != BREACH and e.band == CLOSE for e in p.edges)
        lng = any(e.kind != BREACH and e.band == LONG for e in p.edges)
        if not close:
            return "no close fight"
        if pf.require_long and not lng:
            return "no long line"
    return ""


def validate(p: Plan, pf: Profile) -> str:
    return check(p, pf, True)


# ---- Rewrites on the alpha half ----

def split(h: Plan, edge_index: int, row: int, role: int) -> int:
    e = h.edges[edge_index].copy()
    a, b = h.nodes[e.a], h.nodes[e.b]
    if not (min(a.row, b.row) < row < max(a.row, b.row)):
        return NONE
    col = a.col + tdiv((b.col - a.col) * (row - a.row), b.row - a.row)
    w = add_node(h, role, col, row)
    if w == NONE:
        return NONE
    del h.edges[edge_index]
    link(h, e.a, w, e.kind)
    link(h, w, e.b, e.kind)
    return w


def lane_edges(h: Plan, min_span: int) -> list[int]:
    out = []
    for i, e in enumerate(h.edges):
        a, b = h.nodes[e.a], h.nodes[e.b]
        if not h.walkable(e) or e.kind == CLIMB or not is_ground(a) or not is_ground(b):
            continue
        if a.role == BASE or b.role == BASE:
            continue
        if a.team == NONE and b.team == NONE:
            continue
        if abs(a.row - b.row) >= min_span:
            out.append(i)
    return out


def lane_kind(r: Rng) -> int:
    roll = r.below(6)
    return STREET if roll < 3 else (COVERED if roll < 5 else ALLEY)


def split_lane(h: Plan, pf: Profile, r: Rng) -> bool:
    base, exit_row = h.base(0), -pf.rows + 1
    exits = sum(1 for n in h.nodes if n.role == EXIT)
    if exits >= pf.max_exits:
        return False
    free = [c for c in range(-pf.columns, pf.columns + 1) if h.find(c, exit_row) == NONE]
    if not free:
        return False
    col = r.pick(free)
    ex = add_node(h, EXIT, col, exit_row)
    link(h, base, ex, STREET)
    if h.find(0, 0) == NONE and r.chance(1, 2):
        target = axis(h, 0)
    elif h.symmetry == MIRROR and h.find(col, 0) == NONE:
        target = axis(h, col)
    else:
        target = NONE
        for i, n in enumerate(h.nodes):
            if n.row == 0 and is_ground(n) and (target == NONE or abs(n.col - col) < abs(h.nodes[target].col - col)):
                target = i
    kind = lane_kind(r)
    return link(h, ex, target, kind) != NONE


def fork_lane(h: Plan, pf: Profile, r: Rng) -> bool:
    edges = lane_edges(h, 1)
    if not edges:
        return False
    pick = r.pick(edges)
    e = h.edges[pick].copy()
    frm = e.a if h.nodes[e.a].row < h.nodes[e.b].row else e.b
    to = e.b if frm == e.a else e.a
    if h.nodes[to].row - h.nodes[frm].row >= 3:
        w = split(h, pick, h.nodes[frm].row + 1, LANE)
        if w != NONE:
            frm = w
    f, t = h.nodes[frm], h.nodes[to]
    side = 1 if r.chance(1, 2) else -1
    col = f.col + side
    row = f.row + 1 if t.row - f.row >= 2 else f.row
    if abs(col) > pf.columns or row >= 0:
        return False
    x = add_node(h, LANE, col, row)
    if x == NONE:
        return False
    link(h, frm, x, ALLEY)
    kind = COVERED if r.chance(1, 2) else ALLEY
    return link(h, x, to, kind) != NONE


def insert_choke(h: Plan, pf: Profile, r: Rng) -> bool:
    edges = lane_edges(h, 2)
    if edges:
        pick = r.pick(edges)
        a, b = h.nodes[h.edges[pick].a], h.nodes[h.edges[pick].b]
        lo, hi = min(a.row, b.row), max(a.row, b.row)
        w = split(h, pick, lo + 1 + r.below(hi - lo - 1), CHOKE)
        if w == NONE:
            return False
        for e in h.edges:
            if e.a == w or e.b == w:
                e.kind = ALLEY
                break
        return True
    degree = degrees(h, True)
    plain = [i for i, n in enumerate(h.nodes) if n.team == 0 and n.role == LANE and is_ground(n) and degree[i] == 2]
    if not plain:
        return False
    w = r.pick(plain)
    h.nodes[w].role = CHOKE
    for e in h.edges:
        if (e.a == w or e.b == w) and h.walkable(e):
            e.kind = ALLEY
            break
    return True


def add_connector(h: Plan, pf: Profile, r: Rng, kind: int, mark: int) -> bool:
    deepest = -(pf.rows - 2) if kind == BREACH else -pf.rows + 2
    if deepest > -1:
        return False
    row = deepest + r.below(-deepest)
    cuts = []  # [col, node, edge]
    for i, n in enumerate(h.nodes):
        if n.row == row and n.team == 0 and is_ground(n) and not is_fixed(n):
            cuts.append([n.col, i, NONE])
    for i, e in enumerate(h.edges):
        a, b = h.nodes[e.a], h.nodes[e.b]
        if not h.walkable(e) or e.kind == CLIMB or not is_ground(a) or not is_ground(b):
            continue
        if min(a.row, b.row) < row < max(a.row, b.row):
            cuts.append([a.col + tdiv((b.col - a.col) * (row - a.row), b.row - a.row), NONE, i])
    ue_sort(cuts, lambda x, y: x[0] < y[0])
    pairs = [i for i in range(1, len(cuts)) if cuts[i][0] > cuts[i - 1][0] and cuts[i][0] - cuts[i - 1][0] <= 2]
    if not pairs:
        return False
    i = r.pick(pairs)
    left, right = list(cuts[i - 1]), list(cuts[i])

    def materialize(cut, other):
        if cut[1] != NONE:
            return cut[1]
        w = split(h, cut[2], row, mark)
        if other is not None and other[2] != NONE and other[2] > cut[2]:
            other[2] -= 1
        return w

    a = materialize(left, right)
    if a == NONE:
        return False
    b = materialize(right, None)
    if b == NONE:
        return False
    if kind != BREACH:
        for v in (a, b):
            if h.nodes[v].role == LANE:
                h.nodes[v].role = mark
    return link(h, a, b, kind) != NONE


def attach_vantage(h: Plan, pf: Profile, r: Rng) -> bool:
    if sum(1 for n in h.nodes if n.role == VANTAGE) >= pf.max_vantages:
        return False
    pairs = []
    for i, n in enumerate(h.nodes):
        if n.team != 0 or not is_ground(n) or is_fixed(n) or n.row < -pf.rows + 2:
            continue
        far = h.find(n.col + 2, n.row)
        if far != NONE and not is_fixed(h.nodes[far]) and h.find(n.col + 1, n.row) == NONE and \
                h.find(n.col + 1, n.row, UPPER) == NONE:
            pairs.append((i, far))
    if not pairs:
        return False
    pa, pb = r.pick(pairs)
    a = h.nodes[pa]
    v = add_node(h, VANTAGE, a.col + 1, a.row, UPPER)
    if v == NONE:
        return False
    link(h, pa, v, CLIMB)
    return link(h, pb, v, CLIMB) != NONE


def expand_mid(h: Plan, pf: Profile, r: Rng) -> bool:
    if any(n.role == MID for n in h.nodes):
        return False
    m = axis(h, 0)
    h.nodes[m].role = MID
    left = right = NONE
    for i, n in enumerate(h.nodes):
        if n.row != 0 or not is_ground(n) or i == m:
            continue
        if n.col < 0 and (left == NONE or n.col > h.nodes[left].col):
            left = i
        if n.col > 0 and (right == NONE or n.col < h.nodes[right].col):
            right = i
    if left == NONE or right == NONE:
        return False
    kind = STREET if r.chance(1, 2) else COVERED
    link(h, m, left, kind)
    link(h, m, right, kind)
    return True


def retype_edge(h: Plan, pf: Profile, r: Rng) -> bool:
    edges = lane_edges(h, 0)
    if not edges:
        return False
    e = h.edges[r.pick(edges)]
    was = e.kind
    while e.kind == was:
        e.kind = lane_kind(r)
    return True


def add_plaza(h: Plan, pf: Profile, r: Rng) -> bool:
    """A junction halfway between base and axis opens into a plaza: an open court with cover,
    where fights for a site happen. Not next to a base exit, never a choke."""
    if sum(1 for n in h.nodes if n.role == PLAZA) >= pf.max_plazas:
        return False
    degree = degrees(h, True)
    spots = [i for i, n in enumerate(h.nodes)
             if n.team == 0 and n.level == GROUND and n.role in (LANE, CONNECTOR)
             and -pf.rows + 2 <= n.row <= -1 and degree[i] >= 3]
    if not spots:
        return False
    h.nodes[r.pick(spots)].role = PLAZA
    return True


def straight_lane(h: Plan, pf: Profile, r: Rng) -> bool:
    """An exit straight ahead of the base and a street from it to the centre of the axis."""
    exits = sum(1 for n in h.nodes if n.role == EXIT)
    exit_row = -pf.rows + 1
    if exits >= pf.max_exits or h.find(0, exit_row) != NONE:
        return False
    ex = add_node(h, EXIT, 0, exit_row)
    link(h, h.base(0), ex, STREET)
    kind = STREET if r.chance(2, 3) else COVERED
    return link(h, ex, axis(h, 0), kind) != NONE


def _connector(h, pf, r):
    kind = COVERED if r.chance(1, 2) else ALLEY
    return add_connector(h, pf, r, kind, CONNECTOR)


def _breach(h, pf, r):
    count = sum(1 for e in h.edges if e.kind == BREACH)
    return count < pf.max_breaches and add_connector(h, pf, r, BREACH, LANE)


RULES = (
    ("SplitLane", 3, split_lane),
    ("ForkLane", 3, fork_lane),
    ("InsertChoke", 2, insert_choke),
    ("AddConnector", 3, _connector),
    ("AttachVantage", 3, attach_vantage),
    ("AddBreach", 2, _breach),
    ("ExpandMid", 2, expand_mid),
    ("RetypeEdge", 2, retype_edge),
)
# Grammar 2 appends its rules, so grammar 1 keeps its weights and its stream.
RULES_V2 = RULES + (
    ("AddPlaza", 3, add_plaza),
    ("StraightLane", 2, straight_lane),
)
RULE_BY_NAME = {name: fn for name, _, fn in RULES_V2}


def rules_for(pf: Profile):
    return RULES_V2 if pf.grammar >= 2 else RULES


def axiom(pf: Profile, symmetry: str, r: Rng) -> Plan:
    h = Plan(symmetry)
    base = add_node(h, BASE, 0, -pf.rows)
    left = -(1 + r.below(pf.columns))
    right = 1 + r.below(pf.columns)
    reach = 1 + r.below(min(-left, right))
    for col in (left, right):
        ex = add_node(h, EXIT, col, -pf.rows + 1)
        link(h, base, ex, STREET)
        cross = axis(h, (-reach if col < 0 else reach) if symmetry == HALF_TURN else col)
        kind = lane_kind(r)
        link(h, ex, cross, kind)
    return h


def whole(half: Plan, pf: Profile) -> Plan:
    p = mirror(half)
    finish(p, pf)
    return p


def generate(seed: int, pf: Profile, symmetry: str) -> Plan | None:
    """ERTacticalPlan::Generate: deterministic from the seed."""
    found = generate_half(seed, pf, symmetry)
    if found is None:
        return None
    half, applied, attempt = found
    w = whole(half, pf)
    w.seed, w.attempt, w.rules = seed, attempt, applied
    w.signature = signature(w)
    return w


def generate_half(seed: int, pf: Profile, symmetry: str):
    """The alpha half Generate accepts for a seed: (half, rules applied, attempt), or None."""
    rules = rules_for(pf)
    total = sum(w for _, w, _ in rules)
    for attempt in range(pf.attempts):
        r = Rng(hash_combine(hash_combine(seed & M32, 0x504C414E), attempt))
        half = axiom(pf, symmetry, r)
        applied: list[str] = []
        target = pf.min_rewrites + r.below(pf.max_rewrites - pf.min_rewrites + 1)
        tries = 0
        while tries < target * 6 and len(applied) < target:
            tries += 1
            roll, pick = r.below(total), 0
            while roll >= rules[pick][1]:
                roll -= rules[pick][1]
                pick += 1
            nxt = half.copy()
            if not rules[pick][2](nxt, pf, r):
                continue
            if check(whole(nxt, pf), pf, False):
                continue
            half = nxt
            applied.append(rules[pick][0])
        if len(applied) < pf.min_rewrites:
            continue
        if check(whole(half, pf), pf, True):
            continue
        return half, applied, attempt
    return None


# ---- Signatures and statistics ----

def weisfeiler_lehman(labels: list[int], near: list[list[tuple[int, int]]]) -> int:
    lab = list(labels)
    for _ in range(3):
        nxt = []
        for i in range(len(lab)):
            around = sorted(mix(kind, lab[j]) for j, kind in near[i])
            h = mix(0x57A3, lab[i])
            for v in around:
                h = mix(h, v)
            nxt.append(h)
        lab = nxt
    lab.sort()
    h = mix(0x91E1, len(lab))
    for v in lab:
        h = mix(h, v)
    return h


def signature(p: Plan) -> int:
    labels = [mix(n.role + 1, n.level + 1) for n in p.nodes]
    near = [[] for _ in p.nodes]
    for e in p.edges:
        near[e.a].append((e.b, e.kind + 1))
        near[e.b].append((e.a, e.kind + 1))
    return weisfeiler_lehman(labels, near)


def stats(p: Plan) -> dict:
    """ERTacticalPlan::Stats, with the same field names as plans.csv."""
    g = to_graph(p)
    alpha, omega = p.base(0), p.base(1)
    s = {"nodes": len(p.nodes), "edges": len(g.edges)}
    s["lanes"] = sum(1 for n in p.nodes if n.role == EXIT and n.team == 0)
    s["exits"] = sum(1 for a, b, _, _ in g.edges if (a == alpha) != (b == alpha))
    s["cycles"] = len(g.edges) - g.n + components(g)
    s["upper"] = sum(1 for n in p.nodes if n.level == UPPER)
    s["breaches"] = sum(1 for e in p.edges if e.kind == BREACH)
    s["overlooks"] = sum(1 for e in p.edges if e.kind == OVERLOOK)
    s["chokes"] = sum(1 for n in p.nodes if n.role == CHOKE)
    s["connectors"] = sum(1 for n in p.nodes if n.role == CONNECTOR)
    s["vantages"] = sum(1 for n in p.nodes if n.role == VANTAGE)
    s["mid"] = int(any(n.role == MID for n in p.nodes))
    s["plazas"] = sum(1 for n in p.nodes if n.role == PLAZA)
    bands = [0, 0, 0]
    for e in p.edges:
        if p.walkable(e):
            bands[e.band] += 1
    s["bands"] = bands
    s["disjoint_paths"] = disjoint_paths(g, [alpha], [omega], 8) if alpha != NONE and omega != NONE else 0
    direct = path_length(g, [alpha], [omega])
    lateral = lateral_path_length(g, [alpha], [omega])
    s["direct_m"] = f32(f32(direct) / 100.0)
    s["lateral_ratio"] = f32(f32(lateral) / f32(direct)) if direct > 0 and lateral >= 0 else -1.0
    h = mix(0xC0A5, min(s["disjoint_paths"], 4))
    h = mix(h, min(s["cycles"], 12))
    h = mix(h, min(s["upper"], 3))
    s["coarse"] = mix(h, min(s["exits"], 4))
    return s


def load(path: str) -> Plan:
    with open(path) as f:
        return Plan.from_json(json.load(f))
