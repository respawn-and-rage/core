"""MAP-Elites over tactical plans.

A genome is an axiom seed and a list of genes (rule name, gene seed). Decoding replays the
genes on the alpha half with the shared grammar of plan.py: a gene whose rewrite does not apply,
or breaks a hard rule on the whole plan, is skipped, exactly as the game generator drops it. The
decoded plan must pass every hard rule (plan.validate) to enter the archive.

The archive keeps, per descriptor cell, the plan with the best playability proxy. Every elite
is a complete, validated plan in the game's JSON: the pre-match stage only picks one by seed.
"""
from __future__ import annotations

import random

from . import plan as P

# ---- Descriptors: what makes two plans play differently ----

# name -> (bin edges, label). A value falls in the last bin whose edge it reaches.
DESCRIPTORS = {
    "ways": ((2, 3, 4), "independent ways between bases"),
    # Raised rooms come in mirrored pairs.
    "vertical": ((0, 2, 4), "raised rooms"),
    "long_share": ((0.0, 0.2, 0.4, 0.6), "share of walkable length in long lines"),
    "loops": ((0.0, 0.2, 0.3, 0.4), "independent cycles per node"),
}
DEFAULT_AXES = ("ways", "vertical", "long_share", "loops")


def descriptor_values(p: P.Plan, s: dict) -> dict:
    walk = [e for e in p.edges if p.walkable(e)]
    total = sum(e.steps for e in walk) or 1
    return {
        "ways": s["disjoint_paths"],
        "vertical": s["upper"],
        "long_share": sum(e.steps for e in walk if e.band == P.LONG) / total,
        "loops": s["cycles"] / max(1, s["nodes"]),
    }


def bin_of(value: float, edges: tuple) -> int:
    k = 0
    for i, edge in enumerate(edges):
        if value >= edge:
            k = i
    return k


def cell_of(values: dict, axes: tuple) -> tuple:
    return tuple(bin_of(values[a], DESCRIPTORS[a][0]) for a in axes)


# ---- Playability proxy: graph-only, cheap, uncalibrated ----

def near_routes(g: P.Graph, src: int, dst: int, bound: float, cap: int = 48) -> list[float]:
    """Lengths of simple walks from src to dst no longer than bound, up to cap walks."""
    out: list[float] = []
    # Lower bound to the goal prunes the search.
    to_goal = P.distances(g, dst)
    seen = [False] * g.n

    def walk(v: int, run: float):
        if len(out) >= cap:
            return
        if v == dst:
            out.append(run)
            return
        seen[v] = True
        for ei in g.near[v]:
            a, b, length, _ = g.edges[ei]
            nxt = b if a == v else a
            if seen[nxt] or to_goal[nxt] < 0 or run + length + to_goal[nxt] > bound:
                continue
            walk(nxt, run + length)
        seen[v] = False

    walk(src, 0.0)
    return out


def playability(p: P.Plan, s: dict) -> tuple[float, dict]:
    """Score in [0,1] from graph proxies. Reads only the plan, never geometry; not a balance claim."""
    g = P.to_graph(p)
    alpha, omega = p.base(0), p.base(1)
    direct = P.path_length(g, [alpha], [omega])
    parts = {}

    # Flank: a second way that costs a little more than the direct one, not the same, not far.
    lat = s["lateral_ratio"]
    parts["flank"] = max(0.0, 1.0 - abs(lat - 1.12) / 0.23) if lat > 0 else 0.0

    # Choice: distinct walks within the lateral bound. More near-equal options, more decisions.
    routes = near_routes(g, alpha, omega, direct * 1.35)
    parts["choice"] = min(1.0, (len(routes) - 1) / 8.0)

    # Lane balance: every exit reaches the axis in a comparable time, so no exit is a trap.
    axis_nodes = [i for i, n in enumerate(p.nodes) if n.row == 0 and n.level == P.GROUND]
    exits = [i for i, n in enumerate(p.nodes) if n.role == P.EXIT and n.team == 0]
    reach = [P.path_length(g, [x], axis_nodes) for x in exits]
    reach = [r for r in reach if r >= 0]
    if len(reach) >= 2:
        mean = sum(reach) / len(reach)
        parts["balance"] = max(0.0, 1.0 - (max(reach) - min(reach)) / max(mean, 1.0))
    else:
        parts["balance"] = 0.0

    # Decisions on the way: junctions (degree >= 3) per 25 m of direct walk, saturating at one.
    degree = P.degrees(p, True)
    junctions = sum(1 for i, d in enumerate(degree) if d >= 3 and p.nodes[i].role != P.BASE)
    parts["decisions"] = min(1.0, junctions / max(1.0, direct / 2500.0))

    # Corridors: a walk through plain degree-2 nodes longer than 30 m is dead time.
    longest = 0.0
    for e in p.edges:
        if p.walkable(e):
            longest = max(longest, e.steps * P.STEP_CM)
    parts["corridor"] = 1.0 if longest <= 3000 else max(0.0, 1.0 - (longest - 3000) / 3000)

    # Mixed distances: close, mid and long all present on the walk (long only where the arena holds it).
    bands = s["bands"]
    parts["mix"] = sum(1 for b in bands if b > 0) / 3.0

    weights = {"flank": 2, "choice": 2, "balance": 2, "decisions": 1, "corridor": 1, "mix": 1}
    score = sum(parts[k] * w for k, w in weights.items()) / sum(weights.values())
    parts["routes_within_bound"] = len(routes)
    return score, parts


# ---- Genome ----

def _rule_table(pf: P.Profile):
    rules = P.rules_for(pf)
    return [name for name, _, _ in rules], [w for _, w, _ in rules]


class Genome:
    """Start from the half the game makes for `game_seed` (or, when it is None, from the axiom
    of `axiom`), then replay `genes` on it."""
    __slots__ = ("game_seed", "axiom", "genes")

    def __init__(self, axiom: int, genes: list[tuple[str, int]], game_seed: int | None = None):
        self.axiom, self.genes, self.game_seed = axiom, genes, game_seed

    def to_dict(self) -> dict:
        return {"game_seed": self.game_seed, "axiom": self.axiom, "genes": [[r, s] for r, s in self.genes]}


_START_CACHE: dict = {}


def start_half(genome: Genome, pf: P.Profile, symmetry: str):
    if genome.game_seed is None:
        return P.axiom(pf, symmetry, P.Rng(genome.axiom)), []
    key = (pf.name, symmetry, genome.game_seed)
    if key not in _START_CACHE:
        found = P.generate_half(genome.game_seed, pf, symmetry)
        _START_CACHE[key] = None if found is None else (found[0], found[1])
    hit = _START_CACHE[key]
    return (None, []) if hit is None else (hit[0].copy(), list(hit[1]))


def decode(genome: Genome, pf: P.Profile, symmetry: str):
    """Replays the genes; returns (whole plan, applied rule names) or (None, reason). The plan's
    `replay` is the genome cut to the genes that applied: each gene draws from its own seed and a
    gene that does not apply leaves the half as it was, so the cut genome decodes to the same plan
    (ERTacticalPlan::Decode replays it in the game)."""
    half, applied = start_half(genome, pf, symmetry)
    if half is None:
        return None, "game seed has no plan"
    kept = []
    for rule, seed in genome.genes:
        nxt = half.copy()
        if not P.RULE_BY_NAME[rule](nxt, pf, P.Rng(seed)):
            continue
        if P.check(P.whole(nxt, pf), pf, False):
            continue
        half = nxt
        applied.append(rule)
        kept.append((rule, seed))
    w = P.whole(half, pf)
    broken = P.check(w, pf, True)
    if broken:
        return None, broken
    w.rules = applied
    w.seed = genome.game_seed if genome.game_seed is not None else 0
    w.signature = P.signature(w)
    w.replay = Genome(genome.axiom if genome.game_seed is None else 0, kept, genome.game_seed)
    return w, ""


def random_gene(rng: random.Random, pf: P.Profile) -> tuple[str, int]:
    names, weights = _rule_table(pf)
    return rng.choices(names, weights)[0], rng.getrandbits(32)


def random_genome(rng: random.Random, pf: P.Profile) -> Genome:
    n = rng.randint(pf.min_rewrites, pf.max_rewrites * 2)
    return Genome(rng.getrandbits(32), [random_gene(rng, pf) for _ in range(n)])


def mutate(g: Genome, rng: random.Random, pf: P.Profile, other: Genome | None = None) -> Genome:
    genes = list(g.genes)
    axiom = g.axiom
    for _ in range(1 + (rng.random() < 0.3)):
        op = rng.random()
        if other is not None and op < 0.15:
            cut_a, cut_b = rng.randint(0, len(genes)), rng.randint(0, len(other.genes))
            genes = genes[:cut_a] + list(other.genes[cut_b:])
        elif op < 0.40 or not genes:
            genes.insert(rng.randint(0, len(genes)), random_gene(rng, pf))
        elif op < 0.60:
            del genes[rng.randrange(len(genes))]
        elif op < 0.80:
            i = rng.randrange(len(genes))
            genes[i] = (genes[i][0], rng.getrandbits(32))
        elif op < 0.92 and len(genes) >= 2:
            i, j = rng.randrange(len(genes)), rng.randrange(len(genes))
            genes[i], genes[j] = genes[j], genes[i]
        else:
            axiom = rng.getrandbits(32)
            game_seed = None if rng.random() < 0.5 else rng.randrange(1 << 20)
            return Genome(axiom, genes[: pf.max_rewrites * 3], game_seed)
    return Genome(axiom, genes[: pf.max_rewrites * 3], g.game_seed)


# ---- Archive ----

class Elite:
    __slots__ = ("cell", "fitness", "parts", "values", "stats", "plan", "genome", "traits", "zscores")

    def __init__(self, cell, fitness, parts, values, stats, plan, genome, traits=None, zscores=None):
        self.cell, self.fitness, self.parts, self.values = cell, fitness, parts, values
        self.stats, self.plan, self.genome = stats, plan, genome
        self.traits, self.zscores = traits or {}, zscores or {}


# Share of the score that comes from resembling the reference family, when a target is given.
RESEMBLANCE_WEIGHT = 0.5


def evaluate(genome: Genome, pf: P.Profile, symmetry: str, axes: tuple, target: dict | None = None,
             style: str | None = None):
    """An elite for the archive, or (None, reason). With a builder `style`, a plan the Planned
    builder would reject before laying any geometry (builder.fits) is infeasible too."""
    plan, broken = decode(genome, pf, symmetry)
    if plan is None:
        return None, broken
    if style and pf.grammar >= 2:
        from . import builder
        why = builder.fits(plan, pf, style)
        if why:
            return None, why
    s = P.stats(plan)
    values = descriptor_values(plan, s)
    fit, parts = playability(plan, s)
    traits, zs = {}, {}
    if target:
        from . import families, raster
        traits = raster.plan_traits(plan, pf, s, style or "corridors")
        like, zs = families.resemblance(traits, target)
        parts["graph_score"] = fit
        parts["resemblance"] = like
        w = target.get("weight", RESEMBLANCE_WEIGHT)
        fit = (1 - w) * fit + w * like
    return Elite(cell_of(values, axes), fit, parts, values, s, plan, genome, traits, zs), ""


def _evaluate_job(job):
    genome, pf, symmetry, axes, target, style = job
    return evaluate(genome, pf, symmetry, axes, target, style)


def run(pf: P.Profile, symmetry: str, iterations: int, seed: int = 1, axes: tuple = DEFAULT_AXES,
        initial: int = 200, game_seeds: int = 200, log=None, target: dict | None = None,
        jobs: int = 1, batch: int = 64, style: str | None = None) -> tuple[dict, dict]:
    """Returns (archive cell -> Elite, run counters). Offspring are made in batches from the
    archive as it stood before the batch and inserted in order, so the result depends on the
    seed and the batch size, never on the number of processes."""
    rng = random.Random(seed)
    archive: dict[tuple, Elite] = {}
    counters = {"evaluations": 0, "infeasible": 0, "improved": 0, "reasons": {}}
    pool = None
    if jobs > 1:
        from concurrent.futures import ProcessPoolExecutor
        pool = ProcessPoolExecutor(max_workers=jobs)

    def offer_all(genomes):
        work = [(g, pf, symmetry, axes, target, style) for g in genomes]
        results = pool.map(_evaluate_job, work, chunksize=4) if pool else map(_evaluate_job, work)
        for elite, broken in results:
            counters["evaluations"] += 1
            if elite is None:
                counters["infeasible"] += 1
                counters["reasons"][broken] = counters["reasons"].get(broken, 0) + 1
                continue
            held = archive.get(elite.cell)
            if held is None or elite.fitness > held.fitness:
                archive[elite.cell] = elite
                counters["improved"] += 1

    try:
        # The game's own plans first: in every cell they reach, the archive is at least as good.
        offer_all([Genome(0, [], s) for s in range(game_seeds)])
        offer_all([random_genome(rng, pf) for _ in range(initial)])
        done = 0
        while done < iterations:
            n = min(batch, iterations - done)
            cells = list(archive)
            if not cells:
                kids = [random_genome(rng, pf) for _ in range(n)]
            else:
                kids = [mutate(archive[rng.choice(cells)].genome, rng, pf, archive[rng.choice(cells)].genome)
                        for _ in range(n)]
            offer_all(kids)
            before, done = done, done + n
            if log and before // 2000 != done // 2000:
                best = max(e.fitness for e in archive.values())
                mean = sum(e.fitness for e in archive.values()) / len(archive)
                log(f"  {done}/{iterations} cells={len(archive)} best={best:.3f} mean={mean:.3f}")
    finally:
        if pool:
            pool.shutdown()
    return archive, counters


def grid_size(axes: tuple) -> int:
    n = 1
    for a in axes:
        n *= len(DESCRIPTORS[a][0])
    return n
