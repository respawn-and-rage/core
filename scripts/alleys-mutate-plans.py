"""Sample paired mutations of the measured Alleys district graph, in metres."""
import argparse
import json
import math
import random
from collections import Counter
from pathlib import Path
from zipfile import ZipFile
from PIL import Image, ImageDraw, ImageFont
from alleys_routes import reachable, source_routes

ROOT = Path(__file__).resolve().parents[1] / 'Saved'
INK = '#172936'
STYLE = dict(street=('#ecd3a4',6), alley=('#ecd3a4',4), ramp=('#efb341',5),
             upper=('#6dcbb7',6), square=('#6dcbb7',10), hall=('#bda2e1',10),
             interior=('#bda2e1',4), tunnel=('#bda2e1',5), stairs=('#ff8054',3))


def rotate(p):
    return -p[0], -p[1], p[2]


def mutate(seed, z, bundles, team=3):
    if team not in range(2,9):
        raise ValueError("Team size must be 2 through 8")
    r = random.Random(seed)
    twin = r.choice([True, False])
    xs = [-9,9] if twin else [0]
    options = dict(double=twin, transverse=r.randrange(2), outer=r.randrange(3),
                   ramps=r.choice([-1,0,1]), gallery=r.choice([-1,0,1]),
                   courtyard=r.randrange(2), split=r.randrange(2),
                   central_link=twin and r.randrange(2))
    if team==2:
        options.update(outer=0,courtyard=0,split=0,transverse=0,central_link=False)
    edges = set()

    def path(kind,*points):
        for a,b in zip(points,points[1:]):
            for u,v in [(a,b),(rotate(a),rotate(b))]:
                edges.add((kind,*sorted((u,v))))

    # Project the measured parallel contacts into paired districts.
    # The grammar can drop a branch, split the low street or reconnect its ends.
    if min(map(len,bundles)) < 2:
        raise ValueError('Expected parallel district contacts')
    base = (0,39 if team==2 else 45,0)
    for t in [-1,1]:
        foot = (9*t,31,0)
        mid = (9*t,16,0)
        if options['outer'] != 2 or t < 0:
            path('street',base,foot)
        if options['outer'] and t > 0:
            path('alley',base,(26,45,0),(26,39,0),foot)
        path('street',foot,mid)
        if twin:
            path('street',mid,(9*t,0,0))
        else:
            path('street',mid,(0,8,0),(0,0,0))
        if options['ramps'] in (0,t):
            path('ramp',foot,(44*t,31,z))
            path('upper',(44*t,31,z),(30*t,17,z))
        if options['gallery'] in (0,t):
            path('upper',(18*t,0,z),(18*t,17,z),(30*t,17,z))
    if options['transverse']:
        path('alley',(-9,16,0),(9,16,0))
    if options['split']:
        path('street',(-9,31,0),(9,31,0))
    if options['central_link']:
        path('street',(-9,0,0),(9,0,0))
    path('square',*((x,0,z) for x in [-18,*xs,18]))
    path('tunnel',(max(xs),0,0),(30,0,0))
    path('stairs',(30,0,0),(30,0,z))
    path('hall',(30,-9,z),(30,0,z),(30,9,z))
    for t in [-1,1]:
        path('upper',(30,9*t,z),(30,17*t,z))
    if options['courtyard']:
        path('upper',(30,-17,z),(45,-12,z),(45,12,z),(30,17,z))
    # Move shared anchors once so every incident street follows its room.
    bx, dy = r.choice([29,34,38]), r.choice([-6,-3,0,3,6])
    lane = r.choice([7,9,11])
    merged = r.choice([True,False])
    annex = r.choice([-1,0,1])
    if team==2:
        annex=0
    options.update(merged=merged, annex=annex, hall_x=bx, hall_offset=dy, lane=lane)

    def move(v):
        x,y,h = v
        sign = 1 if x>0 else -1
        if abs(x)==30:
            return sign*bx,y+sign*(dy if abs(y)<17 else dy//2),h
        if abs(x)==9:
            return sign*lane,y,h
        return v

    old,edges = edges,set()
    for kind,a,b in old:
        if kind not in ('square','tunnel'):
            edges.add((kind,*sorted((move(a),move(b)))))
    xs = [-lane,lane] if twin else [0]
    # A merged plaza has one continuous footprint. Separate courts share
    # only a narrow connector. Preserve crossing anchors in either case.
    cuts = sorted(set([-18,*xs,18] if merged else [-18,-6,*xs,6,18]))
    for a,b in zip(cuts,cuts[1:]):
        path('square' if merged or a>=6 or b<=-6 else 'upper',(a,0,z),(b,0,z))
    plazas = [dict(center=(x,0,z),size_m=size) for x,size in (
        [(0,(42,18))] if merged else [(-13,(14,14)),(13,(14,14))])]
    buildings = []
    for sign in (-1,1):
        x,y=sign*bx,sign*dy
        buildings.append(dict(kind='stair_hall',center=(x,y,0),levels=[0,z],
                              size_m=(12,18),doors=[(x,y,0),(x,y-9,z),(x,y+9,z)]))
    if annex:
        # Insert a two-door ground-floor room on a new district loop.
        y=annex*21
        path('tunnel',(max(xs),0,0),(20,0,0),(bx,dy,0))
        path('alley',(lane,annex*16,0),(20,y,0),(26,y,0))
        path('interior',(26,y,0),(34,y,0),(34,y-annex*5,0))
        path('alley',(34,y-annex*5,0),(20,annex*11,0),(20,0,0))
        for sign in (-1,1):
            buildings.append(dict(kind='passage',center=(34*sign,y*sign,0),
                levels=[0],size_m=(16,10),doors=[(26*sign,y*sign,0),
                (34*sign,(y-annex*5)*sign,0)]))
    else:
        path('tunnel',(max(xs),0,0),(bx,dy,0))
    # Grow outwards from the same central district. Dimensions are metres.
    spawn = base[1] if team<=3 else 56+4*(team-4)
    extra_crossings=[]
    def paired_room(kind,x,y,levels,size,doors):
        for sign in (1,-1):
            buildings.append(dict(kind=kind,center=(sign*x,sign*y,0),levels=levels,
                size_m=size,doors=[v if sign==1 else rotate(v) for v in doors]))

    if team>=4:
        start=(0,spawn,0)
        path('street',start,base)
        path('street',(bx,dy,0),(56,0,0))
        for sign in ([1] if team==4 else [-1,1]):
            path('street',start,(38*sign,spawn,0),(56*sign,48,0),(56*sign,24,0),(56*sign,0,0))
        for sign in (-1,1):
            plazas.append(dict(center=(sign*56,sign*48,0),size_m=(14,14)))
    if team>=6:
        # A new stair connects the outer district to an existing ramp landing.
        side=options['ramps'] or 1
        path('stairs',(56,0,0),(56,0,z))
        path('upper',(56,0,z),(56,31*side,z),(44,31*side,z))
        paired_room('stair_hall',56,0,[0,z],(12,14),[(56,0,0),(56,0,z)])
    if team>=7:
        path('alley',(56,-24,0),(74,-24,0),(74,0,0),(74,24,0),(56,24,0))
        for sign in (-1,1):
            plazas.append(dict(center=(74*sign,24*sign,0),size_m=(12,12)))
    if team>=8:
        # Extend the upper walk across the opposite outer street. Its lower
        # node shares XY only. The stair is at the far end of the passage.
        y=-24*side
        cross_y=-16*side
        for sign in (-1,1):
            a,b=(56*sign,0,0),(56*sign,y*sign,0)
            edges.remove(('street',*sorted((a,b))))
        path('street',(56,0,0),(56,cross_y,0),(56,y,0))
        path('upper',(56,0,z),(49,cross_y,z),(56,cross_y,z),(74,y,z))
        path('stairs',(74,y,0),(74,y,z))
        paired_room('stair_hall',74,y,[0,z],(10,10),[(74,y,0),(74,y,z)])
        extra_crossings=[(56,cross_y),(-56,-cross_y)]
        plazas[:]=[a for a in plazas if a['center'][:2] not in [(74,y),(-74,-y)]]
    return dict(spawn_y_m=spawn,extra_crossings_xy_m=extra_crossings,
                buildings=buildings,plazas=plazas,seed=seed,team_size=team,stage='concept',mutations=options,
                crossings_x_m=xs,rise_m=z,edges_kind_from_to_xyz_m=sorted(edges))


def intersects(a,b,c,d):
    """Closed segment test, including collinear contact."""
    def side(p,q,v):
        return (q[0]-p[0])*(v[1]-p[1])-(q[1]-p[1])*(v[0]-p[0])
    return (all(max(a[i],b[i])>=min(c[i],d[i]) and
                max(c[i],d[i])>=min(a[i],b[i]) for i in (0,1))
            and side(a,b,c)*side(a,b,d)<=0 and side(c,d,a)*side(c,d,b)<=0)


def validate(plan):
    adj = {}
    edges = set(plan['edges_kind_from_to_xyz_m'])
    for k,a,b in edges:
        if (k,*sorted((rotate(a),rotate(b)))) not in edges:
            return
        if k=='ramp' and abs(a[2]-b[2]) > .18*math.dist(a[:2],b[:2]):
            return
        adj.setdefault(a,set()).add(b)
        adj.setdefault(b,set()).add(a)
    if min(map(len,adj.values()))<2 or reachable(adj,(0,plan["spawn_y_m"],0))!=set(adj):
        return
    for x,y in crossings(plan):
        top=(x,y,plan['rise_m'])
        if top not in adj or (x,y,0) not in adj or top in adj[x,y,0]:
            return
    flat = [(a,b) for _,a,b in edges if a[2]==b[2]]
    for i,(a,b) in enumerate(flat):
        for c,d in flat[:i]:
            if a[2]==c[2] and not {a,b}.intersection((c,d)) and intersects(a,b,c,d):
                return
    for room in plan['buildings']:
        if any(v not in adj for v in room['doors']):
            return
    # Leave a gap between distinct rooms, including on the upper plaza.
    areas = plan['buildings'] + plan['plazas']
    for i,a in enumerate(areas):
        for b in areas[:i]:
            if not set(a.get('levels',[plan['rise_m']])).intersection(
                    b.get('levels',[plan['rise_m']])):
                continue
            if all(2*abs(a['center'][j]-b['center'][j]) <
                   a['size_m'][j]+b['size_m'][j]+4 for j in (0,1)):
                return
    # Ignore bends when comparing junction patterns. Different signatures
    # guarantee a different abstract network even after suppressing degree two.
    counts=Counter()
    for a,neighbors in adj.items():
        if len(neighbors)==2:
            continue
        for b in neighbors:
            prev=a
            while len(adj[b])==2:
                prev,b=b,next(iter(adj[b]-{prev}))
            counts[tuple(sorted((len(neighbors),len(adj[b]))))]+=1
    plan['cycles']=len(edges)-len(adj)+1
    return counts


def crossings(p):
    return [(x,0) for x in p['crossings_x_m']] + p['extra_crossings_xy_m']


def render(p,n,comparison=False):
    im=Image.new('RGB',(1000,570),INK)
    d=ImageDraw.Draw(im)
    def label(x,y,s,size):
        try:
            f=ImageFont.truetype('/System/Library/Fonts/Helvetica.ttc',size)
        except OSError:
            f=ImageFont.truetype('DejaVuSans.ttf',size)
        d.text((x,y),s,font=f,anchor='mm',fill='white')
    team=p['team_size']
    spawn=p['spawn_y_m']
    scale=2.65 if comparison or team>=7 else (3.2 if team>=4 else 4)
    label(500,27,f"{team}v{team}    /    seed {p['seed']}    /    {len(crossings(p))} incroci su due livelli    /    {p['cycles']} cicli",24)
    for upper,cx in enumerate([250,750]):
        label(cx,63,f"Piano alto   +{p['rise_m']} m" if upper else 'Strada   0 m',20)
        def point(a):
            return cx+round(scale*a[0]),300+round(scale*a[1])
        def box(a,w,h,c):
            x,y=point(a)
            w,h=round(w*scale/4),round(h*scale/4)
            d.rectangle((x-w,y-h,x+w,y+h),fill=c)
        for area in p['plazas']:
            if bool(area['center'][2])!=upper:
                continue
            w,h=area['size_m']
            box(area['center'],2*w,2*h,STYLE['square' if upper else 'street'][0])
        for room in p['buildings']:
            if upper and len(room['levels'])==1:
                continue
            w,h=room['size_m']
            box(room['center'],2*w,2*h,'#443955')
            box(room['center'],2*w-3,2*h-3,STYLE['hall'][0])
        for s in (-1,1):
            if not upper:
                box((0,spawn*s),30,17,STYLE['street'][0])
        for k,a,b in p['edges_kind_from_to_xyz_m']:
            if k=='stairs' or (k!='ramp' and bool(a[2])!=upper):
                continue
            c,w=STYLE[k]
            d.line([point(a),point(b)],fill=c,width=round(w*scale))
            for v in (a,b):
                box(v,w*2,w*2,c)
        for k,a,b in p['edges_kind_from_to_xyz_m']:
            if k=='stairs':
                box(a,11,15,STYLE['stairs'][0])
                x,y=point(a)
                for j in range(-6,7,4):
                    d.line((x-5,y+j,x+5,y+j),fill=INK)
        if not upper:
            for sign in (-1,1):
                box((0,spawn*sign),15,15,INK)
                label(cx,point((0,spawn*sign))[1],'A' if sign<0 else 'B',15)
        for x,y in crossings(p):
            u,v=point((x,y))
            d.ellipse((u-8,v-8,u+8,v+8),outline=INK,width=3)
    label(500,542,'Giallo   rampe comuni ai due disegni      Viola   interni      Arancio   scale      Cerchio   livelli separati',18)
    return im


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--seed',type=int,default=615)
    parser.add_argument('--source',type=Path,default=ROOT/'Testing/AlleysGraph/dust2-superfici.json')
    parser.add_argument('--team-size',type=int,choices=range(2,9),default=3)
    parser.add_argument('--compare',action='store_true')
    args=parser.parse_args()
    g=json.loads(args.source.read_text())
    patch=next(p for p in g['stacked_surfaces'] if p['area_m2']>=20 and p['upper_open_within_5m_ratio']>=.9)
    bundles=source_routes(g,patch)
    out=ROOT/'Exports/Alleys'/f'districts-{args.seed}'
    if args.compare:
        out=out.parent/f'sizes-{args.seed}'
        out.mkdir(parents=True,exist_ok=True)
        for seed in range(args.seed,args.seed+1200):
            plans=[mutate(seed,patch['vertical_separation_m'],bundles,t) for t in range(2,9)]
            if all(validate(p) for p in plans):
                break
        else:
            raise ValueError('No common valid seed')
        sheet=Image.new('RGB',(1000,4060),'#496271')
        with ZipFile(out/'Alleys.zip','w',compression=8) as archive:
            for i,p in enumerate(plans):
                t=p['team_size']
                name=f'{t}v{t}'
                p.update(source_routes=bundles,width_m={k:v[1] for k,v in STYLE.items()})
                im=render(p,i,True)
                sheet.paste(im,(0,580*i))
                im.save(out/(name+'.png'))
                archive.write(out/(name+'.png'),name+'.png')
                archive.writestr(name+'.json',json.dumps(p,indent=2))
                print(name,seed,p['cycles'],len(p['buildings']),len(p['plazas']))
        sheet.save(out/'Alleys.png')
        sheet.thumbnail((600,2200))
        sheet.save(out/'preview.png')
        return
    if args.team_size!=3:
        out=out.parent/f'{out.name}-{args.team_size}v{args.team_size}'
    out.mkdir(parents=True,exist_ok=True)
    pool={}
    for seed in range(args.seed,args.seed+1200):
        p=mutate(seed,patch['vertical_separation_m'],bundles,args.team_size)
        sig=validate(p)
        if sig:
            key=tuple(sorted(sig.items()))
            if args.team_size==2:
                key+=(((-1,p['mutations']['hall_x']),p['mutations']['hall_offset']),)
            pool.setdefault(key,p)
    print(len(pool),'candidate layouts')
    chosen=[]
    def distance(a,b):
        x,y=Counter(dict(a)),Counter(dict(b))
        return sum((x-y).values())+sum((y-x).values())+4*sum(
            pool[a]['mutations'][k]!=v for k,v in pool[b]['mutations'].items())
    for i in range(12):
        candidates=[s for s,p in pool.items() if s not in chosen and p['mutations']['double']==bool(i%2)]
        chosen.append(max(candidates,key=lambda s:min((distance(s,t) for t in chosen),default=-abs(pool[s]['cycles']-6))))
    sheet=Image.new('RGB',(2010,3470),'#496271')
    with ZipFile(out/'Alleys.zip','w',compression=8) as archive:
        for i,s in enumerate(chosen):
            p=pool[s]
            p.update(source_routes=bundles,width_m={k:v[1] for k,v in STYLE.items()})
            im=render(p,i+1)
            sheet.paste(im,(1010*(i%2),580*(i//2)))
            name=f'{i+1:02}'
            im.save(out/(name+'.png'))
            archive.write(out/(name+'.png'),name+'.png')
            archive.writestr(name+'.json',json.dumps(p,indent=2))
        sheet.save(out/'Alleys.png')
        archive.write(out/'Alleys.png','Alleys.png')
    sheet.thumbnail((920,1600))
    sheet.save(out/'preview.png')


if __name__=='__main__':
    main()
