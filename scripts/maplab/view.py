"""Static HTML view of a plan archive: one small drawing per descriptor cell."""
from __future__ import annotations

import base64
import html
import io
import itertools

from . import plan as P
from .elites import DESCRIPTORS

KIND_STYLE = {
    P.STREET: ("#8a8f98", 4.5, ""),
    P.COVERED: ("#c2410c", 4.5, ""),
    P.ALLEY: ("#2f6fdf", 2.2, ""),
    P.CLIMB: ("#169b62", 2.0, "4 3"),
    P.BREACH: ("#d92d2d", 2.2, "1.5 3"),
    P.OVERLOOK: ("#a855f7", 1.5, "2 4"),
}
ROLE_FILL = {
    P.BASE: None, P.EXIT: "#e5e7eb", P.LANE: "#9ca3af", P.MID: "#facc15",
    P.CHOKE: "#db2777", P.VANTAGE: "#169b62", P.CONNECTOR: "#60a5fa", P.PLAZA: "#f97316",
}


def plan_svg(p: P.Plan, rows: int, cols: int, unit: int = 20) -> str:
    pad = unit
    width, height = (2 * cols) * unit + 2 * pad, (2 * rows) * unit + 2 * pad

    def xy(col, row):
        return pad + (col + cols) * unit, pad + (rows - row) * unit  # alpha base at the bottom

    out = [f'<svg viewBox="0 0 {width} {height}" width="{width}" height="{height}" role="img">']
    out.append(f'<rect x="{pad}" y="{pad}" width="{2 * cols * unit}" height="{2 * rows * unit}" class="field"/>')
    ax0, ay = xy(-cols, 0)
    ax1, _ = xy(cols, 0)
    out.append(f'<line x1="{ax0}" y1="{ay}" x2="{ax1}" y2="{ay}" class="axis"/>')
    routes = P.embed(p) or [[] for _ in p.edges]
    for i, e in enumerate(p.edges):
        color, w, dash = KIND_STYLE[e.kind]
        pts = routes[i] if routes[i] else [P.cell(p.nodes[e.a]), P.cell(p.nodes[e.b])]
        coords = " ".join("%d,%d" % xy(*q) for q in pts)
        dash_attr = f' stroke-dasharray="{dash}"' if dash else ""
        out.append(f'<polyline points="{coords}" fill="none" stroke="{color}" stroke-width="{w}" '
                   f'stroke-linecap="round" stroke-linejoin="round"{dash_attr}/>')
    for n in p.nodes:
        x, y = xy(n.col, n.row)
        if n.role == P.BASE:
            fill = "#2f6fdf" if n.team == 0 else "#ea7a1a"
            out.append(f'<circle cx="{x}" cy="{y}" r="{unit * 0.42:.1f}" fill="{fill}" stroke="#111" stroke-width="1"/>')
        elif n.level == P.UPPER:
            s = unit * 0.34
            out.append(f'<rect x="{x - s:.1f}" y="{y - s:.1f}" width="{2 * s:.1f}" height="{2 * s:.1f}" '
                       f'fill="{ROLE_FILL[n.role]}" stroke="#111" stroke-width="1"/>')
        elif n.role == P.CHOKE:
            s = unit * 0.3
            out.append(f'<polygon points="{x},{y - s:.1f} {x + s:.1f},{y} {x},{y + s:.1f} {x - s:.1f},{y}" '
                       f'fill="{ROLE_FILL[n.role]}" stroke="#111" stroke-width="0.8"/>')
        elif n.role == P.PLAZA:
            s = unit * 0.36
            out.append(f'<rect x="{x - s:.1f}" y="{y - s:.1f}" width="{2 * s:.1f}" height="{2 * s:.1f}" rx="3" '
                       f'fill="{ROLE_FILL[n.role]}" stroke="#111" stroke-width="0.8"/>')
        else:
            r = unit * (0.3 if n.role == P.MID else 0.18)
            out.append(f'<circle cx="{x}" cy="{y}" r="{r:.1f}" fill="{ROLE_FILL[n.role]}" stroke="#111" stroke-width="0.8"/>')
    out.append("</svg>")
    return "".join(out)


def radar_png(p: P.Plan, pf: P.Profile, size: int = 150, style: str = "corridors") -> str:
    """The plan as the lab measures it, coloured like a radar: floor grey on a dark surround."""
    from PIL import Image, ImageDraw
    from . import raster
    r = raster.PlanRaster(p, pf, size, style=style)
    img = Image.new("RGB", r.mask.size, (20, 21, 24))
    floor = Image.new("RGB", r.mask.size, (128, 134, 142))
    img.paste(floor, (0, 0), r.mask)
    d = ImageDraw.Draw(img)
    for (x, y), c in ((r.t, (47, 111, 223)), (r.ct, (234, 122, 26))):  # alpha blue, omega orange
        d.ellipse([x - 4, y - 4, x + 4, y + 4], outline=c, width=2)
    buf = io.BytesIO()
    img.save(buf, "PNG")
    return "<img class='radar' alt='' src='data:image/png;base64," + base64.b64encode(buf.getvalue()).decode() + "'>"


LEGEND = [
    ("street", KIND_STYLE[P.STREET]), ("covered passage", KIND_STYLE[P.COVERED]), ("alley", KIND_STYLE[P.ALLEY]),
    ("climb", KIND_STYLE[P.CLIMB]), ("breach (boarded)", KIND_STYLE[P.BREACH]),
]

CSS = """
:root{color-scheme:light dark;--bg:#f7f7f5;--fg:#1d1d1f;--muted:#6b6b70;--card:#fff;--line:#e2e2de;--field:#f1f0ec}
@media (prefers-color-scheme:dark){:root{--bg:#161618;--fg:#ececec;--muted:#9a9aa0;--card:#1f1f22;--line:#333338;--field:#26262a}}
body{margin:0;padding:28px 32px 60px;background:var(--bg);color:var(--fg);font:14px/1.45 -apple-system,system-ui,sans-serif}
h1{font-size:22px;margin:0 0 4px} h2{font-size:16px;margin:30px 0 8px}
.muted{color:var(--muted)} .kpis{display:flex;gap:28px;margin:16px 0 8px;flex-wrap:wrap}
.kpi b{display:block;font-size:22px;font-variant-numeric:tabular-nums}
.legend{display:flex;gap:18px;flex-wrap:wrap;margin:10px 0 0;color:var(--muted);font-size:12.5px}
.legend svg{vertical-align:middle;margin-right:5px}
table{border-collapse:collapse} th{font-weight:500;color:var(--muted);font-size:12px;padding:4px 8px;text-align:center}
td{border:1px solid var(--line);vertical-align:top;padding:6px;background:var(--card);min-width:120px}
td.empty{background:transparent} .meta{font-size:11.5px;color:var(--muted);font-variant-numeric:tabular-nums}
.fit{font-weight:600;color:var(--fg)} .pair{display:flex;gap:6px;align-items:flex-start}
img.radar{width:150px;height:150px;border-radius:3px;image-rendering:pixelated}
.cmp td,.cmp th{min-width:0;padding:3px 10px;text-align:right;font-variant-numeric:tabular-nums} .field{fill:var(--field)} .axis{stroke:var(--muted);stroke-dasharray:3 3;stroke-width:1}
"""


def archive_html(doc: dict) -> str:
    axes = doc["axes"]
    edges = {a: DESCRIPTORS[a][0] for a in axes}
    rows, cols = doc["profile"]["rows"], doc["profile"]["columns"]
    pf = P.Profile(**doc["profile"])
    by_cell = {tuple(e["cell"]): e for e in doc["elites"]}
    total = 1
    for a in axes:
        total *= len(edges[a])
    base = doc.get("baseline", {})
    k = doc.get("counters", {})
    out = [f"<!doctype html><html><head><meta charset='utf-8'><title>Map lab · {html.escape(doc['profile']['name'])} {doc['symmetry']}</title>",
           f"<style>{CSS}</style></head><body>"]
    out.append(f"<h1>Plan archive · {html.escape(doc['profile']['name'])} · {doc['symmetry'].replace('_', ' ')}</h1>")
    out.append("<div class='muted'>Each cell holds the best plan found for that combination of traits. "
               "Scores are graph proxies, not playtests.</div>")
    mean = sum(e["fitness"] for e in doc["elites"]) / max(1, len(doc["elites"]))
    out.append("<div class='kpis'>")
    out.append(f"<div class='kpi'><b>{len(by_cell)}/{total}</b>cells filled</div>")
    out.append(f"<div class='kpi'><b>{mean:.2f}</b>mean score</div>")
    if base:
        out.append(f"<div class='kpi'><b>{base['cells']}/{total}</b>cells reached by {base['seeds']} game seeds</div>")
        out.append(f"<div class='kpi'><b>{base['mean_best']:.2f}</b>their mean best score</div>")
    if k:
        out.append(f"<div class='kpi'><b>{k['evaluations']}</b>plans evaluated in {k.get('seconds', 0):.0f}s</div>")
    out.append("</div><div class='legend'>")
    for label, (color, w, dash) in LEGEND:
        d = f' stroke-dasharray="{dash}"' if dash else ""
        out.append(f"<span><svg width='26' height='8'><line x1='1' y1='4' x2='25' y2='4' stroke='{color}' "
                   f"stroke-width='{w}'{d}/></svg>{label}</span>")
    out.append("<span>◆ choke · ■ raised room · ● yellow: held middle · orange square: plaza</span></div>")
    fam = doc.get("family")
    if fam and doc["elites"]:
        out.append(f"<h2>Against the reference family ({len(fam['members'])} radars)</h2>"
                   "<div class='muted'>Median of each trait: family, archive, and the game's plans for the same seeds. "
                   "The family spread is the robust standard deviation.</div><table class='cmp'><tr><th>trait</th>"
                   "<th>family</th><th>spread</th><th>archive</th></tr>")
        for k, (med, sd) in fam["traits"].items():
            vals = sorted(e["traits"][k] for e in doc["elites"] if k in e.get("traits", {}))
            arc = vals[len(vals) // 2] if vals else float("nan")
            out.append(f"<tr><th>{html.escape(k)}</th><td>{med:.3f}</td><td>{sd:.3f}</td><td>{arc:.3f}</td></tr>")
        out.append("</table>")

    outer, inner_r, inner_c = axes[:-2], axes[-2], axes[-1]

    def label(a, i):
        e = edges[a]
        lo = e[i]
        hi = e[i + 1] if i + 1 < len(e) else None
        if hi is None:
            return f"{lo:g}+"
        if isinstance(lo, int):
            return f"{lo}" if hi - 1 <= lo else f"{lo}–{hi - 1}"
        return f"{lo:g}–{hi:g}"

    for combo in itertools.product(*[range(len(edges[a])) for a in outer]):
        if not any(c[:len(outer)] == combo for c in by_cell):
            continue
        title = " · ".join(f"{DESCRIPTORS[a][1]}: {label(a, i)}" for a, i in zip(outer, combo))
        out.append(f"<h2>{html.escape(title)}</h2>"
                   f"<div class='muted'>Rows: {html.escape(DESCRIPTORS[inner_r][1])}. "
                   f"Columns: {html.escape(DESCRIPTORS[inner_c][1])}.</div><table><tr><th></th>")
        for j in range(len(edges[inner_c])):
            out.append(f"<th>{label(inner_c, j)}</th>")
        out.append("</tr>")
        for i in range(len(edges[inner_r])):
            out.append(f"<tr><th>{label(inner_r, i)}</th>")
            for j in range(len(edges[inner_c])):
                e = by_cell.get(combo + (i, j))
                if not e:
                    out.append("<td class='empty'></td>")
                    continue
                p = P.Plan.from_json(e["plan"])
                s = e["stats"]
                like = e["parts"].get("resemblance")
                worst = max(e.get("zscores", {}).items(), key=lambda kv: abs(kv[1]), default=None)
                extra = (f"<div class='meta'>like family {like:.2f}"
                         + (f" · worst {html.escape(worst[0])} {worst[1]:+.1f}σ" if worst else "") + "</div>") if like is not None else ""
                out.append("<td><div class='pair'>" + plan_svg(p, rows, cols) + radar_png(p, pf, style=doc.get("style", "corridors")) + "</div>" +
                           f"<div class='meta'><span class='fit'>{e['fitness']:.2f}</span> · {s['direct_m']:.0f} m · "
                           f"lat {s['lateral_ratio']:.2f} · {e['parts']['routes_within_bound']} routes</div>" + extra +
                           f"<div class='meta'>{html.escape(' '.join(r[:5] for r in p.rules))}</div></td>")
            out.append("</tr>")
        out.append("</table>")
    out.append("</body></html>")
    return "".join(out)


TRAIT_COLUMNS = ("ways", "route_tortuosity", "spawn_span_rel", "cycles", "blocks", "block_share",
                 "walk_share_bbox", "open_share", "median_width_rel", "compactness", "height_contrast")


def radar_sheet(rows: list) -> str:
    """Each reference radar beside what the lab read from it."""
    out = ["<!doctype html><html><head><meta charset='utf-8'><title>Map lab · reference radars</title>",
           f"<style>{CSS} .ref{{display:inline-block;margin:0 14px 18px 0;vertical-align:top}} "
           ".ref img{width:600px;display:block;border-radius:4px}</style></head><body>",
           "<h1>Reference radars</h1><div class='muted'>Left: radar. Right: walkable floor, skeleton graph, "
           "T (yellow) and CT (blue) spawns as read. Traits only: no layout is reused.</div>"]
    for r in sorted(rows, key=lambda r: (r.get("template") == "", r["name"])):
        vals = " · ".join(f"{k} {r[k]:.2f}" if isinstance(r.get(k), float) else f"{k} {r.get(k)}"
                          for k in TRAIT_COLUMNS if k in r)
        tag = f" · <b>{html.escape(r['template'])}</b>" if r.get("template") else ""
        out.append(f"<div class='ref'><h2>{html.escape(r['name'])}{tag}</h2><img src='{html.escape(r['name'])}.png'>"
                   f"<div class='meta' style='max-width:600px'>{html.escape(vals)}</div></div>")
    out.append("</body></html>")
    return "".join(out)
