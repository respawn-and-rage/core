#!/usr/bin/env python3
"""Map lab: tactical plans, hard rules and MAP-Elites outside Unreal, in seconds.

  python3 scripts/map-lab.py parity                      # Python grammar == C++ grammar
  python3 scripts/map-lab.py evolve --team 3             # archive + HTML for Town 3v3, half-turn
  python3 scripts/map-lab.py evolve --team 8 --symmetry mirror --iterations 20000
  python3 scripts/map-lab.py view Saved/Testing/MapLab/Town-3v3-half_turn/archive.json
  python3 scripts/map-lab.py radars                      # traits of the reference radars
  python3 scripts/map-lab.py families                    # families of references, templates among them
  python3 scripts/map-lab.py calibrate                   # lab drawings against the layouts the Planned test built
  python3 scripts/map-lab.py evolve --template Village --team 1-16   # every size of one family
  python3 scripts/map-lab.py export                      # the archives the game plays (ERPlanArchiveData.inl)

Output lands in Saved/Testing/MapLab/<profile>-<symmetry>/. See docs/TACTICAL_PLAN.md#map-lab.
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import os
import sys
import time
from concurrent.futures import ProcessPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
CORE = os.path.dirname(HERE)
sys.path.insert(0, HERE)

from maplab import elites as E  # noqa: E402
from maplab import plan as P  # noqa: E402
from maplab import raster as R  # noqa: E402
from maplab import view as V  # noqa: E402

PLANS_DIR = os.path.join(CORE, "Saved", "Testing", "TacticalPlans")
LAB_DIR = os.path.join(CORE, "Saved", "Testing", "MapLab")
ARCHIVE_VERSION = 2
REFERENCES = os.path.join(HERE, "maplab", "references.json")
RADAR_DIR = os.path.join(CORE, "Saved", "References", "Radars")
RADAR_OUT = os.path.join(LAB_DIR, "references")


def _parity_row(row: dict):
    pf = P.profile_for("Town", int(row["team"]), int(row.get("_grammar", 1)))
    p = P.generate(int(row["seed"]), pf, row["symmetry"])
    if p is None:
        return row, "no plan"
    s = P.stats(p)
    got = {
        "attempt": str(p.attempt), "signature": f"{p.signature:08x}", "rules": "+".join(p.rules),
        "nodes": str(s["nodes"]), "edges": str(s["edges"]), "lanes": str(s["lanes"]), "exits": str(s["exits"]),
        "disjoint_paths": str(s["disjoint_paths"]), "cycles": str(s["cycles"]), "upper": str(s["upper"]),
        "breaches": str(s["breaches"]), "chokes": str(s["chokes"]), "connectors": str(s["connectors"]),
        "mid": str(s["mid"]), "direct_m": f"{s['direct_m']:.1f}", "lateral_ratio": f"{s['lateral_ratio']:.3f}",
        "coarse": f"{s['coarse']:08x}", "plazas": str(s["plazas"]),
    }
    diff = {k: (v, row[k]) for k, v in got.items() if k in row and row[k] != v}
    return row, diff


def cmd_parity(args) -> int:
    table = os.path.join(PLANS_DIR, "plans.csv")
    if not os.path.exists(table):
        print(f"missing {table}: run EclipseRecoil.Maps.TacticalPlan.Constraints once")
        return 2
    rows = []
    for grammar, name in ((1, "plans.csv"), (2, "plans-g2.csv")):
        path = os.path.join(PLANS_DIR, name)
        if not os.path.exists(path):
            print(f"  no {name}: grammar {grammar} not checked")
            continue
        for r in csv.DictReader(open(path)):
            if int(r["seed"]) < args.seeds:
                r["_grammar"] = grammar
                rows.append(r)
    start = time.time()
    bad = 0
    with ProcessPoolExecutor(max_workers=args.jobs) as pool:
        for row, diff in pool.map(_parity_row, rows, chunksize=32):
            if diff:
                bad += 1
                if bad <= 5:
                    print(f"MISMATCH g{row['_grammar']} {row['symmetry']} {row['team']}v{row['team']} seed{row['seed']}: {diff}")
    # The JSON drawings of the C++ test must pass the Python hard rules unchanged.
    rejected = 0
    jsons = sorted(f for f in os.listdir(PLANS_DIR) if f.startswith("Town-") and f.endswith(".json"))
    for name in jsons:
        d = json.load(open(os.path.join(PLANS_DIR, name)))
        team = int(d["profile"].split("-")[1].split("v")[0])
        p = P.Plan.from_json(d)
        broken = P.validate(p, P.profile_for("Town", team, d.get("grammar", 1)))
        if broken or P.signature(p) != p.signature:
            rejected += 1
            print(f"JSON {name}: {broken or 'signature differs'}")
    print(f"ER_MAP_LAB_PARITY rows={len(rows)} mismatched={bad} json={len(jsons)} rejected={rejected} "
          f"seconds={time.time() - start:.1f}")
    return 0 if bad == 0 and rejected == 0 else 1


def baseline(pf: P.Profile, symmetry: str, seeds: int, axes: tuple, target: dict | None = None,
             style: str | None = None) -> dict:
    """Where the game's own seed generator lands in the descriptor grid, over the seeds whose plan
    the builder can lay."""
    best: dict[tuple, float] = {}
    for seed in range(seeds):
        p = P.generate(seed, pf, symmetry)
        if p is None:
            continue
        s = P.stats(p)
        cell = E.cell_of(E.descriptor_values(p, s), axes)
        elite = E.evaluate(E.Genome(0, [], seed), pf, symmetry, axes, target, style)[0]
        if elite is None:
            continue
        fit = elite.fitness
        best[cell] = max(best.get(cell, 0.0), fit)
    return {"seeds": seeds, "cells": len(best), "mean_best": sum(best.values()) / max(1, len(best)),
            "best": {",".join(map(str, c)): round(v, 4) for c, v in sorted(best.items())}}


def lab_template(name: str) -> str:
    """The template the lab plans for: a template merged into another is planned as that one."""
    merged = json.load(open(REFERENCES)).get("merged", {})
    return merged[name]["into"] if name in merged else name


def team_list(text: str) -> list[int]:
    """'3', '1,2,8' or '1-16'."""
    out = []
    for part in str(text).split(","):
        lo, _, hi = part.partition("-")
        out += list(range(int(lo), int(hi or lo) + 1))
    return out


def cmd_evolve(args) -> int:
    for team in team_list(args.team):
        evolve_one(args, team)
    return 0


def evolve_one(args, team: int) -> int:
    template = lab_template(args.template)
    if template != args.template:
        print(f"{args.template} is merged into {template} in the lab")
    pf = P.profile_for(template, team, args.grammar)
    axes = tuple(args.axes.split(","))
    name = f"{pf.name}-{args.symmetry}" + (f"-g{args.grammar}" if args.grammar > 1 else "")
    if args.resemblance_weight != E.RESEMBLANCE_WEIGHT:
        name += f"-w{round(args.resemblance_weight * 100)}"
    out_dir = os.path.join(LAB_DIR, name)
    os.makedirs(out_dir, exist_ok=True)
    print(f"{name}: grid {pf.rows}x{pf.columns}, {E.grid_size(axes)} cells over {', '.join(axes)}")
    target = None
    if not args.no_resemblance:
        from maplab import families as F
        traits_path, families_path = os.path.join(RADAR_OUT, "traits.json"), os.path.join(RADAR_OUT, "families.json")
        if os.path.exists(traits_path) and os.path.exists(families_path):
            target = F.family_target(template, json.load(open(traits_path)),
                                     json.load(open(families_path))["groups"], json.load(open(REFERENCES))["templates"],
                                     group=args.family)
        if target:
            target["weight"] = args.resemblance_weight
            print(f"  resemblance to radar family {target['group']} ({len(target['members'])} maps), "
                  f"weight {args.resemblance_weight:.2f}")
        else:
            print("  no reference family: run `radars` and `families` first, or pass --no-resemblance")
    start = time.time()
    style = R.STYLE.get(template, "corridors")
    archive, counters = E.run(pf, args.symmetry, args.iterations, args.seed, axes,
                               game_seeds=args.baseline_seeds, log=print, target=target, jobs=args.jobs, style=style)
    counters["seconds"] = time.time() - start
    base = baseline(pf, args.symmetry, args.baseline_seeds, axes, target, style) if args.baseline_seeds else {}
    if base:
        # Cells the game's seeds reach where they still beat the archive: the search missed them.
        base["better_than_archive"] = sorted(k for k, v in base["best"].items()
                                             if tuple(map(int, k.split(","))) not in archive
                                             or archive[tuple(map(int, k.split(",")))].fitness < v - 1e-4)
    elites = []
    for cell in sorted(archive):
        e = archive[cell]
        stats = {k: v for k, v in e.stats.items()}
        stats["coarse"] = f"{stats['coarse']:08x}"
        elites.append({
            "cell": list(cell), "fitness": round(e.fitness, 4), "parts": {k: round(v, 4) for k, v in e.parts.items()},
            "values": {k: round(v, 4) for k, v in e.values.items()}, "stats": stats,
            "genome": e.genome.to_dict(), "replay": e.plan.replay.to_dict(), "plan": e.plan.to_json(pf),
            "traits": {k: round(v, 4) for k, v in e.traits.items()},
            "zscores": {k: round(v, 2) for k, v in e.zscores.items()},
        })
    doc = {
        "version": ARCHIVE_VERSION, "template": template, "team_size": team, "symmetry": args.symmetry,
        "style": style,
        "profile": pf.to_dict(), "axes": list(axes),
        "descriptors": {a: {"edges": list(E.DESCRIPTORS[a][0]), "label": E.DESCRIPTORS[a][1]} for a in axes},
        "search": {"iterations": args.iterations, "seed": args.seed},
        "counters": counters, "baseline": base, "elites": elites,
        "family": ({"group": target["group"], "weight": target["weight"], "members": target["members"], "traits": {k: [round(m, 4), round(sd, 4)] for k, (m, sd) in target["traits"].items()}}
                   if target else None),
    }
    path = os.path.join(out_dir, "archive.json")
    with open(path, "w") as f:
        json.dump(doc, f, indent=1)
    page = os.path.join(out_dir, "index.html")
    with open(page, "w") as f:
        f.write(V.archive_html(doc))
    mean = sum(e["fitness"] for e in elites) / max(1, len(elites))
    line = (f"ER_MAP_LAB_ARCHIVE {name} cells={len(elites)}/{E.grid_size(axes)} mean={mean:.3f} "
            f"evaluations={counters['evaluations']} infeasible={counters['infeasible']} seconds={counters['seconds']:.1f}")
    if base:
        line += f" baseline_cells={base['cells']} baseline_mean={base['mean_best']:.3f} baseline_seeds={base['seeds']}"
        line += f" baseline_better={len(base['better_than_archive'])}"
    print(line)
    print(f"  {os.path.relpath(path, CORE)}\n  {os.path.relpath(page, CORE)}")
    return 0


def _radar_traits(job):
    from maplab import radar as R
    name, mode = job
    r = R.Radar(os.path.join(RADAR_DIR, f"{name}.png"))
    t = R.traits(r)
    R.overlay(r, t).save(os.path.join(RADAR_OUT, f"{name}.png"))
    t.pop("_graph")
    t.update({"name": name, "mode": mode, "spawns_found": int(bool(r.t)) + int(bool(r.ct)),
              "spawn_source": r.spawn_source, "threshold": round(r.threshold, 1), "background": r.background})
    return t


def cmd_radars(args) -> int:
    """Traits of every reference radar, plus a contact sheet to check what was read."""
    ref = json.load(open(REFERENCES))
    os.makedirs(RADAR_OUT, exist_ok=True)
    jobs = [(m[0], m[1]) for m in ref["maps"] if m[0] not in ref.get("exclude", {})
            and os.path.exists(os.path.join(RADAR_DIR, f"{m[0]}.png"))]
    if args.only:
        jobs = [j for j in jobs if j[0] in args.only.split(",")]
    start = time.time()
    with ProcessPoolExecutor(max_workers=args.jobs) as pool:
        rows = list(pool.map(_radar_traits, jobs))
    template_of = {n: t for t, names in ref["templates"].items() for n in names}
    for row in rows:
        row["template"] = template_of.get(row["name"], "")
    with open(os.path.join(RADAR_OUT, "traits.json"), "w") as f:
        json.dump(rows, f, indent=1)
    with open(os.path.join(RADAR_OUT, "index.html"), "w") as f:
        f.write(V.radar_sheet(rows))
    missing = [r["name"] for r in rows if r["spawns_found"] < 2]
    print(f"ER_MAP_LAB_RADARS maps={len(rows)} spawns_missing={len(missing)} seconds={time.time() - start:.1f}")
    if missing:
        print("  no spawn pair: " + ", ".join(missing))
    print(f"  {os.path.relpath(os.path.join(RADAR_OUT, 'index.html'), CORE)}")
    return 0


def cmd_families(args) -> int:
    """Families of the reference radars, templates among them, and plans against their family."""
    from maplab import families as F
    ref = json.load(open(REFERENCES))
    rows = json.load(open(os.path.join(RADAR_OUT, "traits.json")))
    vec, stats = F.standardize(rows)
    groups = F.cluster(vec, args.k)
    templates = ref["templates"]
    report = {"features": list(F.FEATURES), "groups": groups,
              "templates": F.template_report(vec, templates), "pairs": {}}
    names = sorted(t for t in templates if any(n in vec for n in templates[t]))
    for i, a in enumerate(names):
        for b in names[i + 1:]:
            report["pairs"][f"{a}|{b}"] = {k: round(v, 3) for k, v in F.group_split(vec, templates[a], templates[b]).items()}
    with open(os.path.join(RADAR_OUT, "families.json"), "w") as f:
        json.dump(report, f, indent=1)
    group_of = {n: g for g, members in enumerate(groups) for n in members}
    print(f"ER_MAP_LAB_FAMILIES maps={len(vec)} groups={len(groups)}")
    for g, members in enumerate(groups):
        tags = sorted({t for t, ns in templates.items() for n in ns if group_of.get(n) == g})
        print(f"  group {g}: {len(members)} maps; templates: {', '.join(tags) or '-'}")
    print("  template pairs whose references overlap (across <= larger within):")
    for key, v in report["pairs"].items():
        if v["across"] <= max(v["within_a"], v["within_b"]):
            print(f"    {key}: across {v['across']:.2f}, within {v['within_a']:.2f} / {v['within_b']:.2f}")
    return 0


def cmd_calibrate(args) -> int:
    """The lab's drawing of a plan against the layout the Planned builder made of it, from the
    drawing data the `Planned` test writes, per builder style: trait gaps, the builder's column
    pitch per team size and the shop band that best matches the builds."""
    import glob
    import re
    import statistics as st
    from maplab import raster as R
    from maplab import families as F
    keys = list(F.RESEMBLANCE) + ["aspect"]
    ids = {"town": "Town", "alleys": "Alleys", "ruins": "Ruins", "central_building": "CentralBuilding",
           "village": "Village", "fire_training": "FireTraining", "rocky": "Rocky"}
    diffs, pitch, shops, pairs = {}, {}, {}, 0
    for path in sorted(glob.glob(os.path.join(args.dir or PLANS_DIR, "planned-*-*v*-seed*.json"))):
        m = re.search(r"planned-(\w+)-(\d+)v\d+-seed(\d+)", path)
        d = json.load(open(path))
        pj = d.get("plan", {})
        if pj.get("grammar") != 2 or (args.template and m[1] != args.template) or m[1] not in ids:
            continue
        team, style = int(m[2]), R.STYLE[ids[m[1]]]
        pf = P.profile_for("Town", team, 2)
        p = P.generate(pj["seed"], pf, P.HALF_TURN)
        if p is None or f"{p.signature:08x}" != pj["signature"]:
            print(f"  {os.path.basename(path)}: the lab does not make this plan")
            continue
        cols = max(1, max(abs(n.col) for n in p.nodes))
        pitch.setdefault(style, {}).setdefault(team, []).append(d["arena"][0] / 100 / (2 * cols + 1))
        lab = R.plan_traits(p, pf, P.stats(p), style)
        mask, t, ct = R.realized_mask(d)
        real = R.shape_traits(mask)
        shops.setdefault(style, {}).setdefault(team, []).append((p, pf, real))
        real["spawn_span_rel"] = math.dist(t, ct) / math.sqrt(real["_area"])
        for k in keys:
            if k in lab and k in real:
                diffs.setdefault(style, {k: [] for k in keys})[k].append((lab[k], real[k]))
        pairs += 1
    print(f"ER_MAP_LAB_CALIBRATE layouts={pairs}")
    for style in diffs:
        print(f" {style}")
        for k, v in diffs[style].items():
            if v:
                print(f"  {k:18s} lab {st.median(a for a, _ in v):7.3f}  built {st.median(b for _, b in v):7.3f}  "
                      f"mean |lab-built| {sum(abs(a - b) for a, b in v) / len(v):6.3f}")
        print("  column pitch m: " + ", ".join(f"{t}: {st.median(v):.1f}" for t, v in sorted(pitch[style].items())))
        if style == "open":
            continue
        # The shop band depth whose enclosed and walkable shares come closest to the builds.
        fit = {}
        for team, v in sorted(shops[style].items()):
            def miss(depth):
                lab = [R.shape_traits(R.PlanRaster(p, pf, shop_m=depth, style=style).mask) for p, pf, _ in v]
                return sum(abs(st.median(x[k] for x in lab) - st.median(r[k] for _, _, r in v))
                           for k in ("block_share", "walk_share_bbox"))
            fit[team] = min(range(0, 21), key=miss)
        print("  shop band m: " + ", ".join(f"{t}: {d:.1f}" for t, d in fit.items()))
    return 0


# The lab template whose archive each builder family plays (ERPlanArchive::FamilyFor), and the
# family's order in EERPlanFamily.
FAMILY_TEMPLATE = {"corridors": "Town", "yards": "Village", "open": "Rocky"}
FAMILY_ENUM = {"corridors": "Corridors", "yards": "Yards", "open": "Open"}
ARCHIVE_INL = os.path.join(CORE, "Source", "fdm", "ERPlanArchiveData.inl")
ARCHIVE_BUILT = os.path.join(LAB_DIR, "archive-built*.csv")


def cmd_export(args) -> int:
    """The archives the game plays, as ERPlanArchiveData.inl: per family and team size, the best
    `--per-archive` elites by score; with the Archive test's tables (archive-built*.csv), only those
    it built on every template of their family."""
    import glob
    # Per elite, the templates of its family that built it; any failure drops it.
    failed, built, tested = set(), {}, 0
    for table in sorted(glob.glob(args.built)) if args.built else []:
        for row in csv.DictReader(open(table)):
            tested += 1
            key = (row["family"], int(row["team"]), row["signature"])
            if row["built"] != "1" or row["conforms"] != "1":
                failed.add(key)
            else:
                built.setdefault(key, set()).add(row["template"])
    family_templates = {}
    for key, ts in built.items():
        family_templates.setdefault(key[0], set()).update(ts)
    names = [name for name, _, _ in P.RULES_V2]
    genes, elites, dropped, missing = [], [], 0, []
    for family, template in FAMILY_TEMPLATE.items():
        for team in range(1, 17):
            path = os.path.join(LAB_DIR, f"{template}-{team}v{team}-half_turn-g2", "archive.json")
            if not os.path.exists(path):
                missing.append(f"{template} {team}v{team}")
                continue
            doc = json.load(open(path))
            if doc.get("version") != ARCHIVE_VERSION or doc.get("style") != family:
                missing.append(f"{template} {team}v{team} (old archive)")
                continue
            kept = []
            for e in sorted(doc["elites"], key=lambda e: -e["fitness"]):
                key = (family, team, e["plan"]["signature"])
                # With tables, only an elite every template of its family built: an untested one stays out.
                if key in failed or (tested and built.get(key, set()) != family_templates.get(family, set())):
                    dropped += 1
                    continue
                kept.append(e)
            # Archive order: by descriptor cell, so a re-export with the same elites keeps every index.
            for e in sorted(kept[: args.per_archive], key=lambda e: e["cell"]):
                r = e["replay"]
                first = len(genes)
                genes += [(names.index(rule), seed) for rule, seed in r["genes"]]
                elites.append((family, team, int(e["plan"]["signature"], 16),
                               -1 if r["game_seed"] is None else r["game_seed"], r["axiom"], first, len(r["genes"])))
    if not elites:
        print("no archives to export: run `evolve` first")
        return 1
    lines = ["// Generated by scripts/map-lab.py export. Do not edit.",
             "const TCHAR* const ArchiveRules[]={" + ",".join(f'TEXT("{n}")' for n in names) + "};",
             "const FGene ArchiveGenes[]={"]
    lines += [f"{{{i},{seed}u}}," for i, seed in (genes or [(0, 0)])]
    lines.append("};")
    lines.append("const FERPlanElite ArchiveElites[]={")
    for family, team, sig, game_seed, axiom, first, n in elites:
        lines.append(f"{{EERPlanFamily::{FAMILY_ENUM[family]},{team},0x{sig:08x}u,{game_seed},{axiom}u,{first},{n}}},")
    lines.append("};")
    with open(args.out, "w") as f:
        f.write("\n".join(lines) + "\n")
    print(f"ER_MAP_LAB_EXPORT elites={len(elites)} genes={len(genes)} tested_builds={tested} dropped={dropped} missing={len(missing)}")
    for m in missing:
        print(f"  missing {m}")
    print(f"  {os.path.relpath(args.out, CORE)}")
    return 0


def cmd_view(args) -> int:
    doc = json.load(open(args.archive))
    page = os.path.join(os.path.dirname(args.archive), "index.html")
    with open(page, "w") as f:
        f.write(V.archive_html(doc))
    print(page)
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    a = sub.add_parser("parity", help="check the Python grammar against the C++ plan tables")
    a.add_argument("--seeds", type=int, default=516, help="seeds per size and symmetry (C++ table holds 516)")
    a.add_argument("--jobs", type=int, default=os.cpu_count())
    a.set_defaults(fn=cmd_parity)
    a = sub.add_parser("evolve", help="MAP-Elites archive and HTML view for one template, size and symmetry")
    a.add_argument("--template", default="Town")
    a.add_argument("--team", default="3", help="team size, list (1,2,8) or range (1-16)")
    a.add_argument("--symmetry", choices=[P.HALF_TURN, P.MIRROR], default=P.HALF_TURN)
    a.add_argument("--iterations", type=int, default=6000)
    a.add_argument("--seed", type=int, default=1, help="search seed; the archive is deterministic from it")
    a.add_argument("--axes", default=",".join(E.DEFAULT_AXES))
    a.add_argument("--baseline-seeds", type=int, default=200, help="game seeds to compare against (0 skips)")
    a.add_argument("--no-resemblance", action="store_true", help="score on graph proxies only")
    a.add_argument("--resemblance-weight", type=float, default=E.RESEMBLANCE_WEIGHT,
                   help="share of the score from resembling the radar family")
    a.add_argument("--family", type=int, default=None,
                   help="radar family (group of `families`) to resemble; default: the template's")
    a.add_argument("--grammar", type=int, choices=[1, 2], default=2, help="plan grammar version (ERTacticalPlan)")
    a.add_argument("--jobs", type=int, default=os.cpu_count())
    a.set_defaults(fn=cmd_evolve)
    a = sub.add_parser("radars", help="layout traits of the reference radars (Saved/References/Radars)")
    a.add_argument("--only", default="", help="comma-separated map names")
    a.add_argument("--jobs", type=int, default=os.cpu_count())
    a.set_defaults(fn=cmd_radars)
    a = sub.add_parser("families", help="cluster the reference traits and place the templates")
    a.add_argument("--k", type=int, default=6, help="number of families")
    a.set_defaults(fn=cmd_families)
    a = sub.add_parser("calibrate", help="lab drawings of plans against the layouts the Planned test built")
    a.add_argument("--template", default="", help="file id of one template (town, village, rocky...); default all")
    a.add_argument("--dir", default="", help="folder of the Planned test's drawings; default Saved/Testing/TacticalPlans")
    a.set_defaults(fn=cmd_calibrate)
    a = sub.add_parser("export", help="write the archives the game plays to Source/fdm/ERPlanArchiveData.inl")
    a.add_argument("--per-archive", type=int, default=32, help="best elites kept per family and team size")
    a.add_argument("--built", default=ARCHIVE_BUILT, help="the Archive test's tables (a glob); elites they could not build are left out; '' keeps all")
    a.add_argument("--out", default=ARCHIVE_INL)
    a.set_defaults(fn=cmd_export)
    a = sub.add_parser("view", help="rewrite index.html from an archive.json")
    a.add_argument("archive")
    a.set_defaults(fn=cmd_view)
    args = ap.parse_args()
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
