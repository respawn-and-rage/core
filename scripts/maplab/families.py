"""Families of reference radars by layout traits, and how the templates sit among them.

Traits are z-scored over the corpus; distances are Euclidean on the standardized vector, with a
missing value counted at the corpus mean. Clustering is average-linkage agglomerative, so the
result is deterministic.
"""
from __future__ import annotations

import math

FEATURES = (
    "ways", "route_tortuosity", "spawn_span_rel", "cycles_per_100_cells_walk", "block_share",
    "walk_share_bbox", "open_share", "median_width_rel", "compactness", "height_contrast", "aspect",
)


def standardize(rows: list[dict]) -> tuple[dict, dict]:
    stats = {}
    for f in FEATURES:
        vals = [r[f] for r in rows if isinstance(r.get(f), (int, float))]
        mean = sum(vals) / len(vals)
        sd = math.sqrt(sum((v - mean) ** 2 for v in vals) / len(vals)) or 1.0
        stats[f] = (mean, sd)
    vec = {}
    for r in rows:
        vec[r["name"]] = [((r[f] - stats[f][0]) / stats[f][1]) if isinstance(r.get(f), (int, float)) else 0.0
                          for f in FEATURES]
    return vec, stats


def dist(a, b) -> float:
    return math.sqrt(sum((x - y) ** 2 for x, y in zip(a, b)))


def centroid(vs):
    return [sum(c) / len(vs) for c in zip(*vs)]


def cluster(vec: dict, k: int) -> list[list[str]]:
    groups = [[n] for n in sorted(vec)]

    def link(g, h):
        return sum(dist(vec[a], vec[b]) for a in g for b in h) / (len(g) * len(h))

    while len(groups) > k:
        best = None
        for i in range(len(groups)):
            for j in range(i + 1, len(groups)):
                d = link(groups[i], groups[j])
                if best is None or d < best[0]:
                    best = (d, i, j)
        _, i, j = best
        groups[i] = sorted(groups[i] + groups[j])
        del groups[j]
    return sorted(groups, key=len, reverse=True)


def template_report(vec: dict, templates: dict) -> dict:
    """Per template: spread of its references, nearest other templates, nearest unused maps."""
    used = {n for names in templates.values() for n in names}
    cents = {t: centroid([vec[n] for n in names if n in vec]) for t, names in templates.items()
             if any(n in vec for n in names)}
    out = {}
    for t, c in cents.items():
        names = [n for n in templates[t] if n in vec]
        spread = sum(dist(vec[n], c) for n in names) / len(names)
        others = sorted(((dist(c, c2), t2) for t2, c2 in cents.items() if t2 != t))
        nearest_maps = sorted((dist(vec[n], c), n) for n in vec if n not in used)[:6]
        out[t] = {"references": names, "spread": spread,
                  "nearest_templates": [(t2, round(d, 2)) for d, t2 in others[:3]],
                  "candidate_references": [(n, round(d, 2)) for d, n in nearest_maps]}
    return out


def group_split(vec: dict, a: list[str], b: list[str]) -> dict:
    """How separable two reference sets are: mean distance within each, and across."""
    a = [n for n in a if n in vec]
    b = [n for n in b if n in vec]

    def mean_pairs(x, y, same):
        pairs = [(p, q) for i, p in enumerate(x) for j, q in enumerate(y) if not same or i < j]
        return sum(dist(vec[p], vec[q]) for p, q in pairs) / max(1, len(pairs))

    return {"within_a": mean_pairs(a, a, True), "within_b": mean_pairs(b, b, True), "across": mean_pairs(a, b, False)}


# Traits a plan can be compared on, and the smallest spread allowed for each.
RESEMBLANCE = {
    "route_tortuosity": 0.05, "ways": 0.7, "spawn_span_rel": 0.05, "block_share": 0.03,
    "walk_share_bbox": 0.03, "open_share": 0.03, "median_width_rel": 0.01, "compactness": 0.01,
}


def family_of(template: str, groups: list[list[str]], templates: dict) -> int | None:
    """The radar family holding most of the template's references."""
    refs = templates.get(template, [])
    counts = [sum(1 for n in refs if n in g) for g in groups]
    return counts.index(max(counts)) if counts and max(counts) else None


def family_target(template: str, rows: list[dict], groups: list[list[str]], templates: dict,
                  group: int | None = None) -> dict | None:
    """Median and robust spread of each trait over a radar family: `group`, or the one holding most
    of the template's references. The radars decide the family; the template's references only
    point at it. A plan is scored against the whole family, never against one map."""
    if group is None:
        group = family_of(template, groups, templates)
    if group is None or not 0 <= group < len(groups):
        return None
    best = groups[group]
    members = [r for r in rows if r["name"] in best]
    out = {}
    for k, floor in RESEMBLANCE.items():
        vals = sorted(r[k] for r in members if isinstance(r.get(k), (int, float)))
        if len(vals) < 4:
            continue
        med = vals[len(vals) // 2]
        iqr = vals[(3 * len(vals)) // 4] - vals[len(vals) // 4]
        out[k] = (med, max(iqr / 1.349, floor))
    return {"template": template, "group": group, "members": sorted(best), "traits": out}


def resemblance(values: dict, target: dict) -> tuple[float, dict]:
    """Mean Gaussian closeness to the family medians, in [0,1], and the z-score per trait."""
    zs = {}
    for k, (med, sd) in target["traits"].items():
        if isinstance(values.get(k), (int, float)):
            zs[k] = (values[k] - med) / sd
    if not zs:
        return 0.0, zs
    return sum(math.exp(-0.5 * z * z) for z in zs.values()) / len(zs), zs
