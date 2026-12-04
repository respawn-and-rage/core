"""Render paired 3v3 concept graphs. Coordinates in metres, positive y south."""
import json
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
from alleys_routes import reachable, source_routes

root = Path(__file__).resolve().parents[1] / 'Saved'
out = root / 'Exports/Alleys/studies'
out.mkdir(parents=True, exist_ok=True)
g = json.loads((root/'Testing/AlleysGraph/dust2-superfici.json').read_text())
patch = next(p for p in g['stacked_surfaces'] if p['area_m2'] >= 20 and p['upper_open_within_5m_ratio'] >= .9)
routes = source_routes(g, patch)
rise = patch['vertical_separation_m']
ink, road, high, room, stair, ramp = '#182936','#eed7ae','#79cbbb','#ba9ce1','#ff9957','#e8bc54'
sheet = Image.new('RGB',(1470,900),ink)
def label(d,x,y,t,size=22):
    try:
        f=ImageFont.truetype('/System/Library/Fonts/Helvetica.ttc',size)
    except OSError:
        f=ImageFont.truetype('DejaVuSans.ttf',size)
    d.text((x,y),t,font=f,fill='white',anchor='mm')

for i,title in enumerate(['Logge','Doppio sottopasso','Corti laterali']):
    edges=[]
    def path(kind,*points):
        for a,b in zip(points,points[1:]):
            edges.append((kind,a,b))
    # Project the two measured district bundles onto opposite wings.
    xs=[-13,13] if i==1 else [0]
    for x in xs:
        path('street',(x,-30,0),(x,0,0),(x,30,0))
    path('square',*((x,0,rise) for x in [-17,*xs,17]))
    for s in (-1,1):
        x=30*s
        path('upper',(17*s,0,rise),(17*s,18*s,rise),(x,18*s,rise))
        path('hall',(x,-9,rise),(x,0,rise),(x,9,rise))
        path('stairs',(x,0,0),(x,0,rise))
        path('tunnel',(xs[-1 if s>0 else 0],0,0),(19*s,0,0),(x,0,0))
        base=(0,45*s,0)
        for u in xs:
            path('street',base,(u,30*s,0))
        for t in [-1,1]:
            start=(xs[-1 if t>0 else 0],30*s,0)
            if t==s and i!=1:
                start=((19 if i==0 else 22)*s,30*s,0)
                if i==0:
                    path('street',(0,30*s,0),start)
            path('ramp',start,(42*t,30*s,rise))
            path('upper',(42*t,30*s,rise),(30*t,18*s,rise),(30*t,9*s,rise))
        if i==0:
            path('street',base,(19*s,39*s,0),(19*s,30*s,0),(19*s,0,0))
        if i==2:
            # Detour around a court instead of a direct base-to-mid street.
            edges.remove(('street',base,(0,30*s,0)))
            path("street",base,(-14*s,37*s,0),(0,30*s,0))
            path('street',base,(22*s,42*s,0),(22*s,30*s,0),(0,30*s,0))
            path('street',(22*s,30*s,0),(22*s,16*s,0),(19*s,0,0))
            path('upper',(30*s,-18,rise),(45*s,-14,rise),(45*s,14,rise),(30*s,18,rise))
    adj={}
    for k,a,b in edges:
        adj.setdefault(a,set()).add(b)
        adj.setdefault(b,set()).add(a)
    assert reachable(adj,next(iter(adj)))==set(adj) and min(map(len,adj.values()))>=2
    rot=lambda p:(-p[0],-p[1],p[2])
    assert all(rot(b) in adj[rot(a)] for _,a,b in edges)
    for x in xs:
        assert (x,0,rise) not in adj[x,0,0]
    (out/f'{i+1}.json').write_text(json.dumps(dict(title=title,team_size=3,source_routes=routes,
        crossings_x_m=xs,edges_kind_from_to_xyz_m=edges,stage='concept'),indent=2))
    im=Image.new('RGB',(490,900),ink)
    d=ImageDraw.Draw(im)
    label(d,245,31,f'0{i+1}    {title}',26)
    for upper,cy in [(False,253),(True,665)]:
        label(d,245,cy-195,'Piano alto   +5,69 m' if upper else 'Strada   0 m',18)
        def pt(p):return (245+round(3.6*p[0]),cy+round(3.6*p[1]))
        def box(p,w,h,c):
            x,y=pt(p)
            d.rectangle((x-w,y-h,x+w,y+h),fill=c)
        for s in [-1,1]:
            box((30*s,0),26,34,'#453954')
            if not upper:box((0,45*s),30,17,road)
        for k,a,b in edges:
            if k!='ramp' and bool(a[2])!=upper:continue
            c=dict(street=road,square=high,hall=room,tunnel=room,ramp=ramp,upper=high,stairs=stair)[k]
            w=dict(square=39,hall=33,tunnel=17,ramp=19,upper=21,street=23).get(k,12)
            d.line([pt(a),pt(b)],fill=c,width=w)
            for p in (a,b):box(p,w//2,w//2,c)
        for s in [-1,1]:
            p=(30*s,0)
            box(p,10,13,stair)
            x,y=pt(p)
            for j in range(-9,11,4):d.line((x-7,y+j,x+7,y+j),fill=ink)
            if not upper:
                x,y=pt((0,45*s))
                d.text((x,y),'A' if s<0 else 'B',anchor='mm',fill=ink)
        for x in xs:
            u,v=pt((x,0))
            d.ellipse((u-8,v-8,u+8,v+8),outline=ink,width=2)
    sheet.paste(im,(490*i,0))
label(ImageDraw.Draw(sheet),735,872,'Giallo   rampe       Viola   interni       Arancio   scale       Cerchio   incrocio su due quote senza collegamento diretto',21)
sheet.save(out/'Alleys.png')
sheet.resize((735,450)).save(out/'preview.png')
