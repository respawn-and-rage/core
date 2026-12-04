"""Project measured alternate routes into paired Alleys districts and check the built floors."""
from math import hypot
from random import Random

PAIRS = (("West_North", "East_South"), ("East_North", "West_South"))
MAX_BLIND_M = 8.0


def reachable(adj, start):
    seen, todo = {start}, [start]
    while todo:
        for other in adj[todo.pop()]:
            if other not in seen:
                seen.add(other)
                todo.append(other)
    return seen


def source_routes(graph, patch):
    """Find actual parallel two-contact routes out of the lower crossing.

    Surface IDs are elevation regions, not individual rooms. Keep the entire
    source graph, and explicitly record which paths the district adapter uses.
    """
    areas = {s["id"]: s["area_m2"] for s in graph["surfaces"]}
    adj = {n: {} for n in areas}
    for edge in graph["connections"]:
        a, b = edge["from"], edge["to"]
        contacts = edge["contact_pairs_xyz_m"]
        if a not in adj or b not in adj or a == b or not contacts:
            raise ValueError("Invalid measured contact")
        adj[a][b] = adj[b][a] = len(contacts)
    low, high = patch["lower"], patch["upper"]
    if low not in adj or high not in adj or high in adj[low] or reachable(adj, low) != set(adj):
        raise ValueError("Disconnected source or false connection between stacked floors")
    bundles = []
    for target in adj:
        if target in (low, high):
            continue
        via = [v for v in adj[low] if target in adj[v] and len(adj[v]) == 2]
        if len(via) < 2 or areas[target] <= max(areas[v] for v in via):
            continue
        paths = sorted(via, key=lambda v: (-min(adj[low][v], adj[v][target]), v))
        bundles.append((areas[target], target, paths))
    # Assign west/east from the measured centroids, independent of numbering.
    if len(bundles) < 2:
        raise ValueError("Need two measured route bundles for the market districts")
    def center_x(bundle):
        samples = next(s["floor_samples"] for s in graph["surfaces"] if s["id"] == bundle[1])
        return sum(p[0] for p in samples) / len(samples)
    result = []
    for _, target, via in sorted(sorted(bundles, reverse=True)[:2], key=center_x):
        result.append([dict(nodes=[low, v, target],
                            contact_span_m=round(graph["sample_spacing_m"] * min(adj[low][v], adj[v][target]), 2))
                       for v in via])
    return result


def plan(graph, patch, rules, seed=None):
    bundles = source_routes(graph, patch)
    rng = Random(seed)
    if seed is not None:
        # Keep at least one outer circuit. Mutate a district and its half-turn together.
        options = ("closed", "covered_shortcut", "open_alley", "cross_lane")
        rules = rng.choice([(a,b) for a in options for b in options if (a,b)!=("closed","closed")])
    # Work on a new graph every time. Keep measured samples and contacts
    # intact as evidence, with design decisions in separate attributes.
    edits = {}
    for pair, paths, kind in zip(PAIRS, bundles, rules):
        width = min(5., max(3., paths[1]["contact_span_m"]))
        if seed is not None:
            width = round(min(5., max(3., width + rng.uniform(-.7, .7))), 2)
        if kind == "covered_shortcut":
            width = 4.
        fraction = round(rng.uniform(.32,.68), 3) if kind=="cross_lane" else .5
        edits[paths[1]["nodes"][1]] = dict(kind=kind, width_m=width, districts=list(pair),
                                          position_fraction=fraction)
    removed = {n for n,e in edits.items() if e["kind"]=="closed"}
    variant = dict(graph)
    variant["surfaces"] = [dict(s, design=edits[s["id"]]) if s["id"] in edits else s
                           for s in graph["surfaces"] if s["id"] not in removed]
    variant["connections"] = [e for e in graph["connections"]
                              if not removed.intersection((e["from"],e["to"]))]
    if any(removed.intersection((p["lower"],p["upper"])) for p in graph["stacked_surfaces"]):
        raise ValueError("Mutation removes a protected stacked surface")
    before = {s["id"]:set() for s in graph["surfaces"]}
    after = {n:set() for n in before if n not in removed}
    for e in graph["connections"]:
        a,b = e["from"],e["to"]
        before[a].add(b)
        before[b].add(a)
        if a in after and b in after:
            after[a].add(b)
            after[b].add(a)
    if reachable(after,patch["lower"]) != set(after):
        raise ValueError("Mutation disconnects the measured graph")
    if any(len(after[n])<2<=len(before[n]) for n in after):
        raise ValueError("Mutation creates a new dead end")
    variant["removed_surface_ids"] = sorted(removed)
    variant["seed"] = seed
    # Project the edited paths onto the two symmetric district pairs.
    nodes = {s["id"]:s for s in variant["surfaces"]}
    routes = {}
    for pair, paths in zip(PAIRS,bundles):
        alternate = nodes.get(paths[1]["nodes"][1])
        design = alternate["design"] if alternate else dict(kind="closed",width_m=0.)
        for district in pair:
            routes[district] = dict(kind=design["kind"], width_m=design["width_m"],
                                    position_fraction=design.get("position_fraction",.5),
                                    primary=paths[0], alternate=paths[1] if alternate else None,
                                    removed=[] if alternate else [paths[1]])
    return variant, routes


def contact(a, b):
    """XY interval of a usable contact. Check height on the shared edge."""
    x0, x1 = max(a[2], b[2]), min(a[3], b[3])
    y0, y1 = max(a[4], b[4]), min(a[5], b[5])
    if min(x1-x0, y1-y0) < -1e-5 or max(x1-x0, y1-y0) < 1.2:
        return None
    def height(p, x, y):
        return p[6]+(p[7]-p[6])*(x-p[2])/(p[3]-p[2])+(p[9]-p[6])*(y-p[4])/(p[5]-p[4])
    if any(abs(height(a,x,y)-height(b,x,y)) > .24 for x,y in ((x0,y0),(x1,y1))):
        return None
    return x0,x1,y0,y1


def mirror(p):
    name, mat, x0,x1,y0,y1,a,b,c,d,depth = p
    return ["opposite/"+name,mat,-x1,-x0,-y1,-y0,c,d,a,b,depth]


def validate(half, routes):
    """Check the actual half-turn footprint, including both market end conditions."""
    floors = [p for p in half if p[1] in ("Road","Ramp","Plaza") and not p[0].endswith("_roof")]
    floors += [mirror(p) for p in floors]
    adj = {p[0]: {} for p in floors}
    for i,a in enumerate(floors):
        if a[3]<=a[2] or a[5]<=a[4]:
            raise ValueError("Empty floor "+a[0])
        if hypot((a[7]-a[6])/(a[3]-a[2]),(a[9]-a[6])/(a[5]-a[4])) > .1801:
            raise ValueError("Steep floor "+a[0])
        for b in floors[:i]:
            opening = contact(a,b)
            if opening:
                adj[a[0]][b[0]] = adj[b[0]][a[0]] = opening
    missing = set(adj)-reachable(adj,"Lower_road_under_plaza")
    if missing:
        raise ValueError("Disconnected floors: "+str(sorted(missing)))
    if "Plaza_walkable_deck" in adj["Lower_road_under_plaza"]:
        raise ValueError("False vertical crossing")
    # A connected rectangle can still extend far beyond its last doorway.
    # Check both ends of long runs, even when the graph has degree >= 2.
    for p in floors:
        if p[1]=="Plaza":
            continue
        axis = 0 if p[3]-p[2] >= p[5]-p[4] else 2
        lo,hi = p[2+axis:4+axis]
        portals = list(adj[p[0]].values())
        blind = max(min(q[axis] for q in portals)-lo, hi-max(q[axis+1] for q in portals))
        if blind > MAX_BLIND_M:
            raise ValueError(f"Blind run {p[0]}: {blind:.1f} m")
    by_name = {p[0]:p for p in floors}
    for district, opposite in PAIRS:
        if routes[district] != routes[opposite]:
            raise ValueError("Unpaired mutation "+district)
        kind = routes[district]["kind"]
        alley = district+"_market_alley"
        if kind=="closed":
            if alley in adj:
                raise ValueError("Unused alley "+alley)
            continue
        covered = kind=="covered_shortcut"
        link = district+("_covered_shortcut" if covered else "_market_link")
        dest = district+("_side_street" if covered or kind=="cross_lane" else "_corner")
        street = district.split("_")[0]+"_market_street"
        if alley not in adj.get(street,{}) or link not in adj.get(alley,{}) or dest not in adj.get(link,{}):
            raise ValueError("Missing physical route "+district)
        if by_name[alley][5]-adj[alley][link][3] > MAX_BLIND_M:
            raise ValueError("Blind market tail "+district)
    return {"connected_floor_pieces":len(adj),"contacts":sum(map(len,adj.values()))//2}


def compact(half):
    """Same piecewise coordinate changes as BuildGalleria for 3v3."""
    result = []
    for p in half:
        q = list(p)
        for i in (2,3):
            if abs(q[i]) >= 41:
                q[i] += -4.5 if q[i]>0 else 4.5
        for i in (4,5):
            if q[i] >= 46:
                q[i] -= 12
        result.append(q)
    return result
