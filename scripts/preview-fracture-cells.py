"""Compare regular and deterministic clipped Voronoi cells on a 15 cm slab."""
import itertools
import json
import math
import random
import statistics
import time
from pathlib import Path

SIZE = (120, 80, 15)
OUT = Path(__file__).resolve().parents[1] / "Saved/Testing/Fracture"
EPS = 1e-7


def sub(a, b):
    return tuple(x-y for x, y in zip(a, b))


def dot(a, b):
    return sum(x*y for x, y in zip(a, b))


def cross(a, b):
    x, y, z = a
    u, v, w = b
    return y*w-z*v, z*u-x*w, x*v-y*u


def center(points):
    return tuple(statistics.fmean(values) for values in zip(*points))


def box(lo, hi):
    vertices = list(itertools.product(*zip(lo, hi)))
    return [([vertices[i] for i in face], -1) for face in
            ((0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1),
             (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3))]


def clip(faces, normal, offset, neighbor):
    """Keep the half-space containing the seed and label its new shared face."""
    result = []
    section = {}
    for polygon, owner in faces:
        kept = []
        a = polygon[-1]
        da = dot(normal, a) - offset
        for b in polygon:
            db = dot(normal, b) - offset
            if (da > 0) != (db > 0):
                fraction = da / (da-db)
                point = tuple(x + (y-x)*fraction for x, y in zip(a, b))
                kept.append(point)
                section[tuple(round(x, 8) for x in point)] = point
            if db <= 0:
                kept.append(b)
            a, da = b, db
        if len(kept) >= 3:
            result.append((kept, owner))
    if len(section) >= 3:
        points = list(section.values())
        origin = center(points)
        u = sub(points[0], origin)
        v = cross(normal, u)
        points.sort(key=lambda p: math.atan2(dot(sub(p, origin), v), dot(sub(p, origin), u)))
        result.append((points, neighbor))
    return result


def voronoi():
    # Two staggered depth layers, 72 seeds each. All boundaries are clipped
    # to the original slab so an intact floor stays planar.
    rng = random.Random(308)
    seeds = [((i+rng.uniform(.16, .84))*13.333333333333334,
              (j+rng.uniform(.16, .84))*10,
              (k+rng.uniform(.2, .8))*7.5)
             for i, j, k in itertools.product(range(9), range(8), range(2))]
    cells = []
    for index, seed in enumerate(seeds):
        faces = box((0, 0, 0), SIZE)
        radius = math.inf
        for other in sorted(range(len(seeds)), key=lambda n: math.dist(seed, seeds[n])):
            if other == index:
                continue
            target = seeds[other]
            if math.dist(seed, target) > 2*radius + EPS:
                break
            normal = sub(target, seed)
            faces = clip(faces, normal, dot(normal, center((seed, target))), other)
            radius = max(math.dist(seed, p) for face, _ in faces for p in face)
        cells.append((seed, faces))
    return cells


def regular(dims):
    indices = list(itertools.product(*(range(n) for n in dims)))
    ids = {p: i for i, p in enumerate(indices)}
    cells = []
    for p in indices:
        lo = tuple(x*s/n for x, s, n in zip(p, SIZE, dims))
        hi = tuple((x+1)*s/n for x, s, n in zip(p, SIZE, dims))
        faces = []
        for side, (face, _) in enumerate(box(lo, hi)):
            neighbor = list(p)
            neighbor[side//2] += 1 if side % 2 else -1
            faces.append((face, ids.get(tuple(neighbor), -1)))
        cells.append((center((lo, hi)), faces))
    return cells


def volume(seed, faces):
    return sum(dot(sub(face[0], seed), cross(sub(b, seed), sub(c, seed))) / 6
               for face, _ in faces for b, c in zip(face[1:], face[2:]))


def exposed(cells, removed):
    return [(i, polygon, owner) for i, (_, faces) in enumerate(cells) if i not in removed
            for polygon, owner in faces if owner < 0 or owner in removed]


def sample(cells):
    return {i for i, ((x, y, z), _) in enumerate(cells)
            if ((x-60)/22)**2 + ((y-40)/18)**2 + ((z-7.5)/30)**2 < 1}


def validate(cells):
    volumes = [volume(*cell) for cell in cells]
    assert min(volumes) > 0 and abs(sum(volumes)-math.prod(SIZE)) < .001
    for i, (_, faces) in enumerate(cells):
        for face, j in faces:
            if j < 0:
                continue
            reverse, = [f for f, k in cells[j][1] if k == i]
            assert len(face) == len(reverse)
            assert all(min(math.dist(p, q) for q in reverse) < EPS for p in face)
    removed = sample(cells)
    cuts = [face for _, face, j in exposed(cells, removed) if j >= 0]
    times = []
    for _ in range(101):
        start = time.perf_counter_ns()
        exposed(cells, removed)
        times.append(time.perf_counter_ns()-start)
    return dict(cells=len(cells), mean_cm3=round(statistics.mean(volumes), 2),
                min_cm3=round(min(volumes)), max_cm3=round(max(volumes)),
                contacts=sum(j >= 0 for _, faces in cells for _, j in faces)//2,
                removed=len(removed), cut_triangles=sum(len(f)-2 for f in cuts),
                median_full_face_scan_us=round(statistics.median(times)/1000, 1))


def preview(models):
    from PIL import Image, ImageDraw, ImageFont
    image = Image.new("RGB", (1500, 510), "#18212b")
    draw = ImageDraw.Draw(image)
    font = ImageFont.truetype("/System/Library/Fonts/Supplemental/Arial.ttf", 29)
    for col, (label, cells) in enumerate(models.items()):
        draw.text((32+500*col, 25), label, fill="#f5eee0", font=font)
        faces = exposed(cells, sample(cells))
        def project(p):
            x, y, z = p
            return (250+col*500+3.25*(x-60)+.76*(y-40), 285-2.85*(y-40)+.59*(x-60)-1.65*z)
        # Orthographic projection with a depth buffer for the concave opening.
        depth = {}
        for i, face, owner in faces:
            normal = cross(sub(face[1], face[0]), sub(face[2], face[0]))
            length = math.hypot(*normal)
            shade = .60+.38*dot(normal, (-.36, -.48, .80))/length
            base = (237, 170, 104) if owner >= 0 else (224, 208, 177)
            color = tuple(int(c*shade) for c in base)
            for b, c in zip(face[1:], face[2:]):
                vertices = (face[0], b, c)
                (ax, ay), (bx, by), (cx, cy) = map(project, vertices)
                det = (by-cy)*(ax-cx)+(cx-bx)*(ay-cy)
                if abs(det)<EPS:
                    continue
                for x in range(int(min(ax,bx,cx)), int(max(ax,bx,cx))+1):
                    for y in range(int(min(ay,by,cy)), int(max(ay,by,cy))+1):
                        u=((by-cy)*(x-cx)+(cx-bx)*(y-cy))/det
                        v=((cy-ay)*(x-cx)+(ax-cx)*(y-cy))/det
                        if min(u,v,1-u-v)<-EPS:
                            continue
                        z=sum(w*p[2] for w,p in zip((u,v,1-u-v),vertices))
                        if z>depth.get((x,y),-1):
                            depth[x,y]=z
                            image.putpixel((x,y),color)
        draw.text((32+500*col,450),f"{len(cells)} elementi",fill="#bdcbd4",font=font)
    image.save(OUT/"confronto.png")


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    models = {"Griglia da 5 cm": regular((24,16,3)),
              "Griglia a pari volume medio": regular((9,8,2)),
              "Frattura irregolare": voronoi()}
    stats = {name: validate(cells) for name,cells in models.items()}
    print(json.dumps(stats,indent=2))
    (OUT/"misure.json").write_text(json.dumps(stats,indent=2))
    template = Path(__file__).with_name("fracture-preview.html").read_text()
    (OUT/"confronto.html").write_text(template.replace("/*MODELS*/",json.dumps(models)))
    preview(models)


if __name__ == "__main__":
    main()
