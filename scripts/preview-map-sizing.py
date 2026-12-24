#!/usr/bin/env python3
"""Export actual Unreal layouts and dimensioned PNG/SVG plans for any supported team size.

python3 scripts/preview-map-sizing.py --team-size 2 --seeds 42 73 7919 --verify-seeds 512
python3 scripts/preview-map-sizing.py --team-size 4 --seeds 42 --verify-seeds 32
Requires the compiled Editor module and Pillow. Never writes authored assets.
"""
import argparse
import html
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
from statistics import median
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
NAMES = {'CentralBuilding': 'Central Building', 'MiddleEasternAlleys': 'Vicoli',
         'FireTraining': 'Fire Training', 'Village': 'Village', 'Town': 'Town', 'Rocky': 'Rocky', 'Ruins': 'Ruins', 'Wall': 'Wall', 'Twbb': 'Twbb',
         'City': 'City', 'LittleTown': 'Little Town', 'Ramelle': 'Ramelle', 'Turnpike': 'Turnpike'}
NOTES = {'CentralBuilding': 'Edificio centrale: 1 piano + tetto', 'MiddleEasternAlleys': '2 vie, 1 muro centrale, sottopasso',
         'FireTraining': '1 navata lunga e stretta, passerelle locali',
         'Village': '1 blocco, 2 passaggi a gomito + fianchi', 'Town': 'Anello spezzato, corti rientranti e passaggi a L',
         'Rocky': 'Creste, cenge e conca centrale', 'Ruins': 'Corti del tempio, ponti e canale',
         'Wall': 'Muro 7,2 m · corridoi e passerella della torre a +4,2 m',
         'Twbb': 'Gallerie a L · fianchi in quota · sottopasso a gomito',
         'City': 'Vie laterali · tetti dei magazzini',
         'LittleTown': 'Mercato coperto · terrazze comunicanti',
         'Ramelle': 'Due campanili · argini in pietra · ponti coperti',
         'Turnpike': 'Stazione · gallerie sopraelevate · banchine'}
DISTRICTS = {'City', 'LittleTown', 'Ramelle', 'Turnpike'}
BACKGROUND = '#f7f6f1'
PALETTE = ['#c1b5a3', '#aa8070', '#929b9d', '#ad9065', '#b9aa84', '#717c88', '#b6d8d7']
FONT = '/System/Library/Fonts/Supplemental/Arial.ttf'
BOLD = '/System/Library/Fonts/Supplemental/Arial Bold.ttf'


def hull(points):
    pts = sorted(set((round(p[0], 5), round(p[1], 5)) for p in points))
    if len(pts) < 3:
        return pts
    def cross(o, a, b):
        return (a[0]-o[0])*(b[1]-o[1])-(a[1]-o[1])*(b[0]-o[0])
    lo, hi = [], []
    for p in pts:
        while len(lo) >= 2 and cross(lo[-2], lo[-1], p) <= 0:
            lo.pop()
        lo.append(p)
    for p in reversed(pts):
        while len(hi) >= 2 and cross(hi[-2], hi[-1], p) <= 0:
            hi.pop()
        hi.append(p)
    return lo[:-1] + hi[:-1]


class Drawing:
    """One measured drawing rendered to vector SVG and antialiased PNG."""
    def __init__(self, width, height):
        self.width, self.height = width, height
        self.image = Image.new('RGB', (width*2, height*2), BACKGROUND)
        self.draw = ImageDraw.Draw(self.image)
        self.svg = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}">',
                    f'<rect width="100%" height="100%" fill="{BACKGROUND}"/>']
    def line(self, pts, fill, width=1, dash=False):
        if len(pts) < 2:
            return
        coords = [(round(x*2), round(y*2)) for x, y in pts]
        if dash:
            phase=0.0
            for (x,y),(a,b) in zip(pts,pts[1:]):
                distance=math.hypot(a-x,b-y); at=0.0
                while at<distance-1e-6:
                    length=min(5-phase%5,distance-at)
                    if length<1e-6:
                        phase=(phase+1e-5)%10
                        continue
                    if phase<5:
                        t=at/distance; u=(at+length)/distance
                        self.draw.line([(2*(x+(a-x)*t),2*(y+(b-y)*t)),(2*(x+(a-x)*u),2*(y+(b-y)*u))],fill=fill,width=max(1,round(width*2)))
                    at+=length; phase=(phase+length)%10
        else:
            self.draw.line(coords, fill=fill, width=max(1,round(width*2)))
        attr=' stroke-dasharray="5 5"' if dash else ''
        self.svg.append(f'<polyline points="'+ ' '.join(f'{x:.2f},{y:.2f}' for x,y in pts)+f'" fill="none" stroke="{fill}" stroke-width="{width}"{attr}/>')
    def polygon(self, pts, fill, outline=None, width=1):
        if len(pts) < 3:
            self.line(pts,outline or fill,width)
            return
        self.draw.polygon([(x*2,y*2) for x,y in pts],fill=fill)
        if outline:
            self.draw.line([(x*2,y*2) for x,y in pts+[pts[0]]],fill=outline,width=max(1,round(width*2)))
        self.svg.append('<polygon points="'+' '.join(f'{x:.2f},{y:.2f}' for x,y in pts)+f'" fill="{fill}" stroke="{outline or fill}" stroke-width="{width}"/>')
    def text(self, x, y, text, size=20, color='#243440', bold=False, center=False):
        font=ImageFont.truetype(BOLD if bold else FONT,size*2)
        self.draw.text((x*2,y*2),text,font=font,fill=color,anchor='mt' if center else 'lt')
        self.svg.append(f'<text x="{x}" y="{y+size*.85}" font-family="Arial,sans-serif" font-size="{size}" fill="{color}" font-weight="{"bold" if bold else "normal"}" text-anchor="{"middle" if center else "start"}">{html.escape(text)}</text>')
    def circle(self,x,y,r,fill):
        self.draw.ellipse(((x-r)*2,(y-r)*2,(x+r)*2,(y+r)*2),fill=fill)
        self.svg.append(f'<circle cx="{x}" cy="{y}" r="{r}" fill="{fill}"/>')
    def save(self,path):
        path.with_suffix('.svg').write_text('\n'.join(self.svg+['</svg>']))
        self.image.resize((self.width,self.height),Image.Resampling.LANCZOS).save(path.with_suffix('.png'))


PLAYABILITY=False


# Metres above the spawn court. Keep the same bins for every Rocky seed.
ROCKY_ELEVATION_COLORS = (
    '#28164f', '#493582', '#8572bb', '#e1edf7', '#b6dcec', '#78c4d7', '#5ba997',
    '#b5cb83', '#f0d368', '#e69a46', '#ca583b', '#872d39',
)


def rocky_elevation_color(height):
    height = 0 if abs(height)<0.10 else height
    band = max(0, min(len(ROCKY_ELEVATION_COLORS)-1, math.floor(height/2)+3))
    return ROCKY_ELEVATION_COLORS[band]


def rocky_elevation_legend(d, x, y):
    d.text(x, y, 'Quota sopra le basi (m)', 18, bold=True)
    for i, color in enumerate(ROCKY_ELEVATION_COLORS):
        left = x+i*72
        d.polygon([(left,y+28),(left+68,y+28),(left+68,y+47),(left,y+47)],color)
        low=2*i-6
        label = f'{low}…{low+2}' if i+1<len(ROCKY_ELEVATION_COLORS) else f'{low}+'
        d.text(left+34,y+53,label,14,center=True)
    d.text(x,y+76,'Terreno e sommità delle rocce · marrone: cenge · tratteggio viola: tunnel, fucsia: cavità',15)


def wall_stairs(plan):
    if plan.get('central_family')=='Safehouse' and plan['crossing_rule']==2:
        # The divider flight crosses the symmetry seam on the garden side of the house.
        edge=plan['building_center'][0]+plan['building_size_m'][0]/2
        for r in plan['routes']:
            pts=r['points']
            if r['kind']=='stairs' and pts[0][0]>edge and pts[0][1]<0<pts[-1][1]:
                return pts
    return []


def card(d, plan, x, y, w, h, scale):
    ident=plan['template']; tw,th,_=plan['dimensions_m']; n=plan['team_size']
    geography = plan.get('village_geography', 0)
    village_names = ('Village', 'Borgo sulle due rive', 'Isola del mulino', 'Canale sinuoso', 'Borgo allagato')
    name = village_names[geography] if geography else (plan.get('town_family') or plan.get('fire_family') or plan.get('alley_family') or plan.get('central_family') or plan.get('rocky_landform') or plan.get('ruins_family') or NAMES[ident])
    d.text(x+24,y+14,name,26,bold=True)
    area=plan['area_m2']
    horizontal = ident == 'Twbb'
    width, height = (th, tw) if horizontal else (tw, th)
    dw,dh=(f'{width:.1f}',f'{height:.1f}') if plan.get('central_family') else (f'{width:g}',f'{height:g}')
    d.text(x+24,y+49,f'{dw} × {dh} m  |  {area:,.0f} m²'.replace(',', ' '),23,bold=True)
    zone_count=len(plan.get("spawn_zones",[]))//2
    zone_note=f" · {zone_count} zone/squadra" if zone_count else ""
    d.text(x+24,y+81,f'{n} vs {n} · seed {plan["seed"]}{zone_note}',17,color='#64717a')
    ox=x+w/2-width*scale/2; oy=y+135+(h-240-height*scale)/2
    def p(v):
        px, py = (v[1], -v[0]) if horizontal else (v[0], v[1])
        return (ox+(px+width/2)*scale,oy+(py+height/2)*scale)
    outline=([p((tw*.5*math.cos(i*math.tau/128),th*.5*math.sin(i*math.tau/128),0)) for i in range(128)]
             if plan.get('circular') else [(ox,oy),(ox+width*scale,oy),(ox+width*scale,oy+height*scale),(ox,oy+height*scale)])
    d.polygon(outline,'#e9e8e0',None if horizontal else '#697a83',1.3)
    terrain=plan.get('terrain_grid') if not geography else None
    rocky=ident=='Rocky' and terrain is not None
    # The exported spawn point is one metre above its supporting surface.
    datum=plan['spawns'][0]['point'][2]-1 if rocky and plan['spawns'] else 0
    if terrain:
        gx,gy,_=terrain['origin']
        spacing,cols,heights=terrain['spacing'],terrain['columns'],terrain['heights']
        top=max(max(heights),.01)
        for j in range(len(heights)//cols-1):
            y0,y1=max(gy+j*spacing,-th/2),min(gy+(j+1)*spacing,th/2)
            if y0>=y1:
                continue
            for i in range(cols-1):
                x0,x1=max(gx+i*spacing,-tw/2),min(gx+(i+1)*spacing,tw/2)
                if x0>=x1 or (plan.get('circular') and ((x0+x1)/tw)**2+((y0+y1)/th)**2>1):
                    continue
                k=j*cols+i
                elevation_m=(heights[k]+heights[k+1]+heights[k+cols]+heights[k+cols+1])/4
                t=max(0,min(1,elevation_m/top))
                color=rocky_elevation_color(elevation_m-datum) if rocky else '#%02x%02x%02x'%(round(235-45*t),round(234-26*t),round(220-44*t))
                if plan.get("alley_family"):
                    color=("#adcbda" if elevation_m<-.2 else "#f4efdc" if elevation_m<.6 else "#e9cd94" if elevation_m<1.4 else "#d1aa6e")
                d.polygon([p((x0,y0)),p((x1,y0)),p((x1,y1)),p((x0,y1))],color)
    profile=plan.get('village_terrain_profile',[])
    if profile:
        def elevation(yy):
            for (a,ha),(b,hb) in zip(profile,profile[1:]):
                if yy<=b:return ha+(hb-ha)*max(0,min(1,(yy-a)/(b-a)))
            return profile[-1][1]
        top=max(k[1] for k in profile)
        for i in range(100):
            ya=-th/2+th*i/100;yb=-th/2+th*(i+1)/100
            t=elevation((ya+yb)/2)/max(top,.01)
            color='#%02x%02x%02x'%(round(235-45*t),round(234-26*t),round(220-44*t))
            d.polygon([p((-tw/2,ya)),p((tw/2,ya)),p((tw/2,yb)),p((-tw/2,yb))],color)
    for at in range(0,math.ceil(tw),5):
        span=th/2*math.sqrt(max(0,1-(2*at/tw-1)**2)) if plan.get('circular') else th/2
        d.line([p((at-tw/2,-span)),p((at-tw/2,span))],'#d9ded8',.6)
    for at in range(0,math.ceil(th),5):
        span=tw/2*math.sqrt(max(0,1-(2*at/th-1)**2)) if plan.get('circular') else tw/2
        d.line([p((-span,at-th/2)),p((span,at-th/2))],'#d9ded8',.6)
    if 'shore_x_m' in plan:
        start=math.acos(max(-1,min(1,2*plan['shore_x_m']/tw)))
        arc=[start+(math.tau-2*start)*i/96 for i in range(97)]
        d.polygon([p((tw*.5*math.cos(t),th*.5*math.sin(t))) for t in arc],'#81b6c5')
    for a,b in plan.get('village_water', []):
        d.polygon([p(a),p((b[0],a[1])),p(b),p((a[0],b[1]))],'#81b6c5')
    for poly in canal_polygons(plan):
        d.polygon([p(v) for v in poly], '#81b6c5')
    for f in plan['floors']:
        d.polygon([p(v) for v in f], '#f5f1e4','#b3ae9d',.7)
    if ident=='CentralBuilding' and plan.get('circular') and not plan.get('central_hill') and plan['hill_height_m']>0:
        hx,hy=p(plan['hill_center'])
        d.text(hx,hy-10,f'COLLINA +{plan["hill_height_m"]:.1f} m',12,color='#72894f',bold=True,center=True)
    # These cut-outs are outside the street. Clip the grid before drawing
    # the facades so the projecting and recessed blocks remain visible.
    if ident in DISTRICTS:
        for footprint in plan.get('inaccessible_ground', []):
            d.polygon([p(v) for v in footprint], BACKGROUND, BACKGROUND, 1.5)
    for deck in plan.get('upper_decks',[]):
        d.polygon([p(v) for v in deck['outline']],'#d8e6eb','#7598aa',1)
    # Ground constructions first; upper footprints use a lighter outline.
    solids=sorted(plan['solids'],key=lambda s:min(v[2] for v in s['corners']))
    for s in solids:
        z0=min(v[2] for v in s['corners']); z1=max(v[2] for v in s['corners'])
        if z1<0:
            continue
        poly=[p(v) for v in hull(s['corners'])]
        if rocky:
            d.polygon(poly,rocky_elevation_color(z1-datum),'#54616b',.65)
        elif z0>s.get('ground_z_m',0)+1.9:
            if poly and ident!='CentralBuilding':
                d.line(poly+[poly[0]],'#a3b4bd',.65)
        else:
            d.polygon(poly, PALETTE[s['material'] % len(PALETTE)],'#45565c' if ident=='FireTraining' else '#66706d',1 if ident=='FireTraining' else .4)
    for s in plan.get('shell',[]):
        poly=[p(v) for v in s]
        if min(v[2] for v in s)<1.9:
            d.line(poly+[poly[0]],'#697a83',max(1,scale*.15))
    for footprint in plan.get('inaccessible_ground', []):
        poly=[p(v) for v in footprint]
        if rocky and poly:
            d.line(poly+[poly[0]],'#343c46',.85)
        elif ident == 'Twbb':
            d.polygon(poly, BACKGROUND)
        elif not rocky and ident not in DISTRICTS:
            d.polygon(poly, '#171c20', '#171c20', .8)
    if 'cloister_bounds' in plan:
        (x0,y0,_),(x1,y1,_)=plan['cloister_bounds']
        corners=[p((x0,y0)),p((x1,y0)),p((x1,y1)),p((x0,y1))]
        d.line(corners+[corners[0]],'#784725',2,True)
    family=plan.get('central_family')
    if family in ('Bank','Safehouse'):
        for solid in solids:
            corners=solid['corners']
            ys=[v[1] for v in corners]
            zs=[v[2] for v in corners]
            thickness=.12 if family=='Bank' else .4
            if abs(min(ys)+thickness/2)<.001 and abs(max(ys)-thickness/2)<.001 and max(zs)-min(zs)>.95:
                xs=[v[0] for v in corners]
                d.line([p((min(xs),0)),p((max(xs),0))],'#473c39',3.3)
    flight=wall_stairs(plan)
    if flight:
        d.line([p(v) for v in flight],'#a54b1e',3.2)
    streets=alley_streets(plan) if plan.get("alley_family") else []
    crossings_drawn=0
    for route in plan['routes']:
        kind=route['kind']
        if kind in ('town_street','town_interior') or (kind=='stairs' and ident not in ('Wall','Twbb','Ramelle','Turnpike')):
            continue
        color={'connector':'#2b817b','lower':'#7043a2','tunnel':'#7043a2','upper':'#186d84',
               'ramp':'#186d84','rock_shelf':'#a96a35','ford':'#26798c','bridge':'#875424','cave':'#9c2f84'}.get(kind,'#6d9462')
        if streets and kind=='crossing':
            color=ALLEY_ROUTE_COLORS[streets.index(route['points']) % len(ALLEY_ROUTE_COLORS)]
        if ident in DISTRICTS and kind=='stairs':color='#ad5b1d'
        if kind=='cross_alley':color='#168e99'
        if plan.get('central_family') and kind=='crossing':
            color='#31663a' if crossings_drawn==0 else '#a54b1e'
            crossings_drawn+=1
        if ident=='Wall' and kind=='upper' and all(v[1]==0 for v in route['points']):
            continue
        if (ident=='Wall' and kind in ('crossing','stairs')) or (ident=='Twbb' and kind=='stairs'):
            color='#42a8c0'
        d.line([p(v) for v in route['points']],color,3 if kind in ('connector','tunnel','upper','ramp') else 1.8,kind in ('lower','tunnel','cave'))
        if family=='Safehouse' and kind=='upper':
            a,b=p(route['points'][-1])
            d.circle(a,b,3.2,'#186d84')
        if kind=='connector':
            cx,cy=p((0,0,0));d.text(cx,cy-20,'PASSAGGIO',11,color=color,bold=True,center=True)
    if plan.get('town_family'):
        mx,my=p((0,0))
        d.circle(mx,my,5,'#ffffff');d.circle(mx,my,3,'#6b485a')
        for route in plan['routes']:
            color={'town_street':'#a5511b','town_interior':'#206d89'}.get(route['kind'])
            if color:
                pts=[p(v) for v in route['points']]
                d.line(pts,color,3.0)
                for end in (pts[0],pts[-1]):d.circle(*end,3,color)
    draw_dust_doors(d,plan.get('dust_doors',[]),p)
    for portico in plan.get('monastery_porticos',[]):
        draw_portico(d,portico,p)
    for window in plan.get('mirage_windows',[]):
        draw_mirage_window(d,window,p)
    for i,path in enumerate(streets):
        marker=min(path,key=lambda v:abs(v[1]+.14*th))
        a,b=p(marker)
        d.circle(a,b,4,'#ffffff');d.circle(a,b,2.8,ALLEY_ROUTE_COLORS[i % len(ALLEY_ROUTE_COLORS)])
    if plan.get('central_family') or ident in DISTRICTS:
        for v in plan.get('roof_ladders',[]):
            a,b=p(v)
            d.polygon([(a,b-4),(a+4,b),(a,b+4),(a-4,b)],'#533e84')
    if plan['template']=='Wall':
        for v in plan.get('wall_ladders',[]):
            a,b=p(v)
            d.circle(a,b,6,'#f7f6f1')
            d.polygon([(a,b-4),(a+4,b),(a,b+4),(a-4,b)],'#533e84')
        d.text(x+w-252,y+75,'Rombi viola · scale a pioli',15,color='#533e84')
        d.text(x+w-252,y+96,'Azzurro · corridoio rialzato',15,color='#24728c')
    for firing in plan.get('firing_positions',[]):
        d.line([p(v) for v in firing['path']],'#386d91',2)
        fx,fy=p(firing['point']);d.circle(fx,fy,3.5,'#386d91');d.text(fx+7,fy-14,'F',13,color='#386d91',bold=True)
    for room in plan.get('room_details',[]):
        if room['base']:
            continue
        rw,rh,_=room['size_m'];cx,cy=p(room['center'])
        size=max(10,min(16,int(min(rw,rh)*scale/7)))
        d.text(cx,cy+10,f'{rw:g} × {rh:g} m',size,color='#53636b',bold=True,center=True)
    for team in (0,1):
        positions=[s['point'] for s in plan['spawns'] if s['team']==team]
        for v in positions:
            a,b=p(v); d.circle(a,b,2.8,'#217ab6' if team==0 else '#d97732')
        zones=[z for z in plan.get('spawn_zones',[]) if z['team']==team]
        if zones:
            for i,zone in enumerate(zones):
                a,b=p(zone['center']);label=('A' if team==0 else 'O')+str(i+1)
                label_y=b-38 if horizontal else (b-25 if team==0 else b+10)
                d.text(a,label_y,label,13,color='#17629a' if team==0 else '#ae5726',bold=True,center=True)
                d.line([p(v) for v in zone['exit']],'#568b69',1.5)
        elif positions:
            center=[sum(v[k] for v in positions)/len(positions) for k in (0,1)]
            a,b=p(center)
            d.text(a,b-28 if team==0 else b+10,'ALPHA' if team==0 else 'OMEGA',13,color='#17629a' if team==0 else '#ae5726',bold=True,center=True)
    if PLAYABILITY and 'tactical' in plan:
        for edge in plan['tactical']['edges']:
            d.line([p(v) for v in edge],'#3f6fb5',1)
        for sight in plan['tactical']['sight']:
            d.line([p(v) for v in sight],'#c8332b',1.2,True)
        for v in plan['tactical']['chokes']:
            a,b=p(v); d.circle(a,b,5,'#b5258f')
    # Dimension lines are in metres, along the actual arena boundary.
    d.line([(ox,oy-13),(ox+width*scale,oy-13)],'#60727c',1)
    for a in (ox,ox+width*scale):
        d.line([(a,oy-18),(a,oy-8)],'#60727c',1)
    d.text(ox+width*scale/2,oy-35,f'{dw} m',15,center=True)
    d.text(ox+width*scale+8,oy+height*scale/2,f'{dh} m',15)
    if 'ground_floor_area_m2' in plan:
        floor=plan['ground_floor_area_m2']
        d.text(x+24,y+h-102,f'Pavimento utile {floor:,.0f} m² · {floor/(tw*th)*100:.0f}% della pianta'.replace(',',' '),15,color='#53636b')
    d.text(x+24,y+h-78,f'Obiettivo {plan["target_area_m2"]:g} m² ±10% · scarto {(area/plan["target_area_m2"]-1)*100:+.1f}%',15,color='#53636b')
    note=NOTES[ident] if n<=2 or ident in DISTRICTS else 'Vincoli e topologia adattati alla squadra'
    if ident in DISTRICTS:
        upper = [r['points'] for r in plan['routes'] if r['kind']=='upper' and r['points']]
        if upper and ident=='Ramelle':
            # Route coordinates are one metre above the standing surface.
            tower_height = max(point[2] for path in upper for point in path) - 1
            note += f' · celle campanarie a +{tower_height:.1f} m'.replace('.', ',')
        elif upper:
            distance = max(sum(math.dist(a, b) for a,b in zip(path, path[1:])) for path in upper)
            note += f' · percorso in quota di {distance:.1f} m'.replace('.', ',')
    if plan.get('town_family'):
        note='Mercato e botteghe · galleria centrale coperta' if plan['town_family']=='Chinatown' else 'Banana e appartamenti · strada centrale scoperta'
    if ident=='Rocky' and terrain:
        center_col=round(-gx/spacing)
        center_row=round(-gy/spacing)
        center=heights[center_row*cols+center_col]-datum
        center=0 if abs(center)<.05 else center
        lookouts=[route['points'][-1][2]-1-datum for route in plan['routes'] if route['kind']=='upper']
        note=f'Centro {center:+.1f} m'
        if lookouts:
            note+=f' · arrivo salita {max(lookouts):+.1f} m'
        if any(route['kind']=='ford' for route in plan['routes']):
            note+=' · guado centrale'
        if any(route['kind']=='cave' for route in plan['routes']):
            note+=' · cavità coperta'
    elif plan.get('alley_family'):
        orientation='longitudinale' if plan['underpass_axis']==1 else 'trasversale'
        note=(f'{len(streets)} strade principali · chiostro con padiglione' if 'cloister_bounds' in plan
              else f'{len(streets)} strade principali · tunnel {orientation}')
    elif ident=='FireTraining':
        crossing=next((r for r in plan['routes'] if r['kind']=='crossing'),None)
        top=crossing['points'][0][2]-1 if crossing else 0
        note=f"{plan.get('ground_rooms',0)} stanze interne · {plan.get('ground_covers',0)} coperture · soffitto {plan.get('indoor_height_m',0):g} m · rete a +{top:g} m · "+{0:'passerelle a H',1:'ponti sfalsati',2:'anello sopraelevato',3:'doppi gomiti',4:'raccordi sfalsati',5:'passerella a S',6:'torre centrale'}.get(plan.get('catwalk_variant',0),'')
    elif ident=='CentralBuilding':
        if plan.get('circular') and 'building_size_m' in plan:
            bw,bd,_=plan['building_size_m'];floors=plan['building_floors']
            shapes={0:'rettangolare',1:'a H',2:'a croce',3:'a gradoni',4:'ali a L · patio est',5:'ali a L · patio ovest',6:'H con galleria'}
            rules={1:'aperto',2:'muro 3,4 m con scala',3:'rete con annessi' if family=='Bank' else 'ringhiera con annesso'}
            note=f"{bw:g} × {bd:g} m · {shapes.get(plan['central_shape'],'')} · {floors} "+('piano' if floors==1 else 'piani')+' · '+rules.get(plan['crossing_rule'],'')
            if plan.get('secondary_buildings'):note+=f" · {plan['secondary_buildings']} edifici minori"
            elif plan.get('central_hill'):note+=' · collina centrale'
        else:
            note=('Arena circolare · '+('edificio sulla collina' if plan.get('central_hill') else 'edificio a ovest · collina a est') if plan.get('circular') else 'Arena rettangolare · nucleo centrale e tetto')
    elif ident=='Village':
        note=f'{plan["blocks"]} '+('blocco' if plan['blocks']==1 else 'blocchi')+f' · {plan.get("storeys",1)} '+('piano' if plan.get("storeys",1)==1 else 'piani')+f' · {plan.get("ground_cover_pockets",0)} ripari a terra'
        if profile:
            center=elevation(0);base=profile[0][1]
            note+=f' · centro +{center:g} m / basi +{base:g} m'
        else:note+=' · terreno piano'

    d.text(x+24,y+h-55,note,16,color='#53636b')
    d.line([(x+25,y+h-24),(x+25+10*scale,y+h-24)],'#324b59',3)
    d.text(x+35+10*scale,y+h-32,'10 m',14)
    if horizontal:
        legend = [('Vie a terra', '#6d9462'), ('Sottopassi', '#7043a2'), ('Passerelle', '#186d84')]
        for index, (label, color) in enumerate(legend):
            key_x = x + w - 365 + index * 110
            d.line([(key_x, y+h-24), (key_x+18, y+h-24)], color, 3, label == 'Sottopassi')
            d.text(key_x+24,y+h-32,label,14,color=color)


def central_storeys(plan, output):
    cx,cy,base=plan['building_center']
    width,depth,height=plan['building_size_m']
    count=plan['building_floors']
    stride=height/count
    sheet=Drawing(420*count,535)
    sheet.text(20,16,f'{plan["central_family"]} · seed {plan["seed"]} · edificio',25,bold=True)
    sheet.text(20,56,'Sezione a 1,30 m dal pavimento · blu per le scale interne · pallino sul lato alto',16)
    inside=lambda v: abs(v[0]-cx)<=width/2+.08 and abs(v[1]-cy)<=depth/2+.08
    flights=[r['points'] for r in plan['routes'] if r['kind']=='stairs' and all(inside(v) for v in r['points'])]
    for level in range(count):
        left=level*420
        floor=base+level*stride
        cut=floor+1.30
        sheet.text(left+20,103,['Piano terra','Primo piano','Secondo piano'][level],20,bold=True)
        def pos(v):
            return left+210+(v[0]-cx)*15,322+(v[1]-cy)*15
        for s in plan['solids']:
            corners=s['corners']
            if min(v[2] for v in corners)<=cut<=max(v[2] for v in corners) and all(inside(v) for v in corners):
                sheet.polygon([pos(v) for v in hull(corners)],PALETTE[s['material']%len(PALETTE)],'#526266',.8)
        for path in flights:
            bottom=min(v[2] for v in path)-1
            top=max(v[2] for v in path)-1
            if abs(bottom-floor)<.3 or abs(top-floor)<.3:
                sheet.line([pos(v) for v in path],'#32758b',2.5,abs(top-floor)<.3)
                sheet.circle(*pos(max(path,key=lambda v:v[2])),3.5,'#32758b')
        sheet.line([(left+20,513),(left+95,513)],'#324b59',3)
        sheet.text(left+103,505,'5 m',15)
    (output/f'CentralBuilding-seed{plan["seed"]}-piani.svg').write_text('\n'.join(sheet.svg+['</svg>']))


def family_report(plans, output):
    n=plans[0]['team_size']
    descriptions={
        'Lake':'La villa ha tre piani e sporge sull’acqua. Le scale di riva, gli ingressi asciutti e le dépendance sulla collina offrono tre destinazioni distinte.',
        'Bank':'Una rete centrale alta 3,54 m divide i piazzali. Si cambia metà campo passando per la banca o per uno dei due edifici con porte contrapposte, uno a ovest e uno a est.',
        'Safehouse':'Due tratti di muro in mattoni alti 3,4 m collegano la casa al perimetro. Si può attraversare la casa o scavalcare il muro con la scala in giardino. Ogni squadra ha una scala a pioli sul proprio lato. Dal tetto quattro gradini portano a un affaccio sugli accessi alla base opposta.'
    }
    groups={name:[q for q in plans if q['central_family']==name] for name in descriptions}
    groups={name:items for name,items in groups.items() if items}
    scale=min(min(445/p['dimensions_m'][0],390/p['dimensions_m'][1]) for p in plans)
    overview=Drawing(620*len(groups),735)
    overview.text(24,18,f'Central Building  /  {n} contro {n}',32,bold=True)
    overview.text(24,65,'Un esempio per famiglia · stessa scala · griglia di 5 m',20)
    cells=[]
    sections=[]
    for col,(name,items) in enumerate(groups.items()):
        preferred={'Bank':6,'Safehouse':4}.get(name)
        first=next((q for q in items if q['central_shape']==preferred),items[0])
        card(overview,first,col*620,102,620,623,scale)
        cells.append(f'<tr><th><a href="#{name}">{name}</a></th><td>{len(items)}</td>'
                     f'<td>{first["target_area_m2"]:,.0f}</td><td>{first["area_m2"]:,.0f}</td>'
                     f'<td>{first["building_floors"]}</td></tr>'.replace(',',' '))
        figures=[]
        for plan in items:
            stem=f'CentralBuilding-seed{plan["seed"]}'
            # A common physical scale in the gallery; the linked detail fills the page.
            central_storeys(plan,output)
            thumb=Drawing(620,630)
            card(thumb,plan,0,0,620,625,scale)
            thumb.image.resize((620,630),Image.Resampling.LANCZOS).save(output/f'{stem}-scala.png')
            paths=[r['points'] for r in plan['routes'] if r['kind']=='crossing']
            lengths=[sum(math.dist(a[:2],b[:2]) for a,b in zip(path,path[1:])) for path in paths]
            details=[]
            if name=='Bank' and len(lengths)==3:
                details.append(f'Banca {lengths[0]:.0f} m · edificio ovest {lengths[1]:.0f} m · edificio est {lengths[2]:.0f} m')
            elif name=='Safehouse' and len(lengths)==3:
                flight=wall_stairs(plan)
                garden=sum(lengths[1:])+sum(math.dist(a[:2],b[:2]) for a,b in zip(flight,flight[1:]))
                details.append(f'Casa {lengths[0]:.0f} m · giardino e scala sul muro {garden:.0f} m')
            elif len(lengths)>=2:
                details.append(f'Percorso interno {lengths[0]:.0f} m · fianco {lengths[-1]:.0f} m')
            if name=='Lake':
                water=plan['water_area_m2']
                details.append(f'Bacino {water:,.0f} m² ({water/plan["area_m2"]:.1%}) · fuori bacino {plan["area_m2"]-water:,.0f} m²'.replace(',',' '))
            if plan['screened_outer_flank']:
                details.append('Il tratto centrale del fianco è coperto.')
            if plan['flank_through_house']:
                details.append('L’annesso sul fianco ha due uscite.')
            figures.append(f'<figure><a href="{stem}.svg"><img loading="lazy" src="{stem}-scala.png" alt="{name}, pianta del seed {plan["seed"]}"></a>'
                           f'<figcaption>{"<br>".join(details)}<br><a href="{stem}-piani.svg">Interni piano per piano</a></figcaption></figure>')
        widths=[q['dimensions_m'][0] for q in items]
        lengths=[q['dimensions_m'][1] for q in items]
        summary=(f'Nei {len(items)} esempi la larghezza varia da {min(widths):.1f} a {max(widths):.1f} m '
                 f'e la lunghezza da {min(lengths):.1f} a {max(lengths):.1f} m. ')
        if name=='Safehouse':
            summary+=(f'{sum(q["central_shape"] in (4,5) for q in items)} case hanno le ali a L e '
                      f'{sum(q["screened_outer_flank"] for q in items)} hanno il tratto di giardino coperto.')
        elif name=='Bank':
            summary+=f'{sum(q["central_shape"]==6 for q in items)} edifici hanno la galleria tra le ali.'
        else:
            summary+=f'Le ville presentano {len({q["central_shape"] for q in items})} forme in pianta.'
        sections.append(f'<section id="{name}"><h2>{name}</h2><p>{descriptions[name]}</p><p>{summary}</p>'
                        f'<div class="grid">{"".join(figures)}</div></section>')
    overview.save(output/f'overview-{n}v{n}')
    water_note=''
    if 'Lake' in groups:
        lake=groups['Lake']
        fractions=[q['water_area_m2']/q['area_m2'] for q in lake]
        water_note=(f'<h2>Quanto pesa l’acqua?</h2><p>In queste {len(lake)} Lake il bacino occupa dal {min(fractions):.1%} al {max(fractions):.1%} '
                    'del perimetro, inclusa la proiezione sotto la villa. È già compreso nel budget. '
                    'Nella Lake di CS:GO la componente principale della mesh di navigazione misura circa 10 621 m² in proiezione. '
                    'Rimuovendo le aree etichettate Water rimangono 8 305 m². Il contributo esclusivo di Water è quindi circa il 22%. '
                    'La misura originale unisce le superfici navigabili in proiezione usando 2,54 cm per unità. Quella del generatore descrive il bacino geometrico.</p>')
    (output/'index.html').write_text(f'''<!doctype html><html lang="it"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Central Building · confronto {n}v{n}</title><style>
*{{box-sizing:border-box}}body{{margin:2rem auto;padding:0 1.2rem;max-width:1450px;background:#f7f6f1;color:#243440;font:17px/1.55 system-ui}}
h1,h2{{line-height:1.2}}h1{{font-size:clamp(2rem,4vw,3.4rem);margin-bottom:.4rem}}p{{max-width:90ch}}a{{color:#175d68}}table{{border-collapse:collapse}}td,th{{text-align:right;padding:.45rem .85rem;border-bottom:1px solid #bdc8c5}}th:first-child{{text-align:left}}
.grid{{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,355px),1fr));gap:1.1rem}}img{{display:block;width:100%;height:auto}}
figure{{margin:0;border:1px solid #c3cdca}}figcaption{{padding:.55rem .9rem;min-height:4rem;font-size:.93rem}}section{{margin-top:3rem}}
</style><h1>Central Building · {n} contro {n}</h1><p>{len(plans)} mappe generate in Unreal. Le miniature usano la stessa scala. Seleziona una pianta per aprire il dettaglio vettoriale.</p>
<table><thead><tr><th>Famiglia</th><th>Mappe</th><th>Budget m²</th><th>Area m²¹</th><th>Piani</th></tr></thead><tbody>{''.join(cells)}</tbody></table>
<p>¹ Area al suolo del primo esempio per famiglia, arrotondata al metro quadrato. Griglia di 5 m. I punti blu e arancio indicano le partenze. La linea scura trasversale segna la rete o il muro. La linea verde scura attraversa l’edificio, la linea color rame segue il fianco, l’azzurro indica il bacino. I rombi viola segnano le scale a pioli, i punti azzurro scuro gli affacci di Safehouse.</p>
<a href="overview-{n}v{n}.svg"><img src="overview-{n}v{n}.png" alt="Tre piantine rappresentative alla stessa scala"></a>{water_note}
<p>Le distanze sono le lunghezze in pianta delle traversate esportate dal generatore, ciascuna fra i propri estremi. Tempi di contatto e vantaggio di posizione richiedono partite giocate.</p>
{''.join(sections)}</html>''')


ALLEY_ROUTE_COLORS = ('#1e7161', '#b94b20', '#3765a1')


def alley_streets(plan):
    """Order surface routes by west-to-east position on Alpha's approach."""
    station = -.14 * plan['dimensions_m'][1]
    streets = [r['points'] for r in plan['routes'] if r['kind']=='crossing']
    return sorted(streets, key=lambda path: min(path, key=lambda p:abs(p[1]-station))[0])


def alley_section(streets, depth, station):
    """Side elevation of the approach from Alpha to the map centre."""
    width,height=380,105
    left,right,zero=34,width-12,76
    def x(y):
        return right+y/depth*(right-left)
    def y(z):
        return zero-24*z
    parts=[f'<svg viewBox="0 0 {width} {height}" role="img" aria-label="Profilo delle strade da Alpha al centro">']
    for level in range(3):
        parts.append(f'<path d="M{left} {y(level)}H{right}" stroke="#c8c9bd"/><text x="2" y="{y(level)+4}">{level} m</text>')
    parts.append(f'<path d="M{x(station):.1f} 15V{zero}" stroke="#697981" stroke-dasharray="3 3"/>')
    for i,path in enumerate(streets):
        points=" ".join(f'{x(p[1]):.1f},{y(p[2]-1):.1f}' for p in path if p[1]<=0)
        parts.append(f'<polyline points="{points}" fill="none" stroke="{ALLEY_ROUTE_COLORS[i]}" stroke-width="2"/>')
    parts.append(f'<text x="{left}" y="98">−{depth:g} m</text><text x="{right}" y="98" text-anchor="end">centro</text></svg>')
    return ''.join(parts)


def draw_dust_doors(d, doors, project, detail=False):
    for door in doors:
        hinges=door['leaves']
        if door['kind']=='mid':
            d.line([project(door['path'][0]),project(door['junction'])],'#af3065',2,True)
            d.circle(*project(door['junction']),3,'#af3065')
        if detail:
            d.line([project(v) for v in door['path']],'#137c80',2)
        for hinge,tip in zip(hinges[::2],hinges[1::2]):
            d.line([project(hinge),project(tip)],'#71341e',4 if detail else 2.4)
            d.circle(*project(hinge),3 if detail else 1.7,'#502311')


def clipped_footprint(corners,xmin,xmax,ymin,ymax):
    polygon=hull(corners)
    # Clip surrounding buildings at the edge of the inset, including
    # long facades whose corners all lie outside this view.
    for axis,edge,sign in ((0,xmin,1),(0,xmax,-1),(1,ymin,1),(1,ymax,-1)):
        if not polygon:break
        clipped=[]
        for a,b in zip(polygon[-1:]+polygon[:-1],polygon):
            a_in=(a[axis]-edge)*sign>=0
            b_in=(b[axis]-edge)*sign>=0
            if a_in!=b_in:
                t=(edge-a[axis])/(b[axis]-a[axis])
                clipped.append((a[0]+t*(b[0]-a[0]),a[1]+t*(b[1]-a[1])))
            if b_in:clipped.append(b)
        polygon=clipped
    return polygon


def draw_mirage_window(d,w,project):
    for route in ('flank','connector'):
        d.line([project(p) for p in w[route]],'#087c73',2.6)
    d.line([project(w['window']),project(w['mid'])],'#a52161',2.5,True)
    for point,color in ((w['window'],'#a52161'),(w['connector'][0],'#087c73')):
        d.circle(*project(point),4,color)


def draw_portico(sheet, portico, project):
    for name,color in (('flank_exit','#718579'),('court_exit','#49998e'),('covered','#007d6b'),
                       ('ascent','#a06322'),('rear_exit','#a06322')):
        sheet.line([project(p) for p in portico[name]],color,2)
    sheet.line([project(portico['view']),project(portico['crossing'])],'#a42764',2,True)
    sheet.circle(*project(portico['view']),3,'#a42764')


def portico_detail(plan,output):
    portico=next(p for p in plan['monastery_porticos'] if p['view'][1]<0)
    sheet=Drawing(900,515)
    sheet.text(20,15,f'Monastery   /   3v3   /   seed {plan["seed"]}',24,bold=True)
    points=sum((portico[k] for k in ('covered','court_exit','flank_exit','ascent','rear_exit')),[])
    xmin=min(p[0] for p in points)-2
    xmax=max(p[0] for p in points)+2
    ymin=min(p[1] for p in points)-1.6
    ymax=max(p[1] for p in points)+1.7
    scale=min(393/(xmax-xmin),300/(ymax-ymin))
    z=portico['covered'][0][2]-1
    roof=portico['view'][2]-1
    for i,title in enumerate((f'Portico e bivio   +{z:.1f} m',f'Tetto e scale   +{roof:.1f} m')):
        sheet.text(20+i*445,56,title.replace('.',','),19,bold=True)
        def project(p):
            return (25+i*445+(p[0]-xmin)*scale,95+(p[1]-ymin)*scale)
        for poly in portico['deck']:
            sheet.polygon([project(p) for p in poly],'#dae7df' if i==0 else '#e5d5ba','#a29d8a',.8)
        for solid in plan['solids']:
            corners=solid['corners']
            if min(p[2] for p in corners)> (roof+1.5 if i else z+1.9) or max(p[2] for p in corners)< (roof+.05 if i else z+.6):continue
            poly=clipped_footprint(corners,xmin,xmax,ymin,ymax)
            if poly:sheet.polygon([project(p) for p in poly],'#a09889','#918b81',.8)
        if i==0:
            for name,color in (('flank_exit','#56958b'),('court_exit','#56958b'),('covered','#007862')):
                sheet.line([project(p) for p in portico[name]],color,3)
            for label,pt,dx,dy in (('Ingresso',portico['covered'][0],-22,-23),
                                    ('Bivio',portico['covered'][-1],6,-20),('Chiostro',portico['court_exit'][-1],-15,6),
                                    ('Vicolo',portico['flank_exit'][-1],-16,-22)):
                x,y=project(pt);sheet.circle(x,y,3.5,'#106c5f');sheet.text(x+dx,y+dy,label,14,bold=True)
        else:
            for name in ('ascent','rear_exit'):
                sheet.line([project(p) for p in portico[name]],'#95581a',2.5)
            sheet.line([project(portico['view']),project(portico['crossing'])],'#a42764',3,True)
            for name,label,offset in (('view','Affaccio',(5,-22)),('crossing','Passaggio',(-20,6))):
                x,y=project(portico[name])
                sheet.circle(x,y,3.5,'#a42764')
                sheet.text(x+offset[0],y+offset[1],label,14,bold=True)
            x,y=project(portico['rear_exit'][-1])
            sheet.text(x-36,y-22,'Al vicolo',14,bold=True)
    sheet.line([(22,420),(22+2*scale,420)],'#344650',3)
    sheet.text(30+2*scale,412,'2 m',14)
    sheet.text(20,449,'Verde · percorsi a terra     Ocra · salite e discese     Rosa · visuale sul passaggio',17)
    sheet.text(20,484,'Il dettaglio mostra il lato Alpha. La pianta completa include entrambi i portici.',15)
    sheet.save(output/f'MiddleEasternAlleys-seed{plan["seed"]}-portici')


def mirage_detail(plan, output):
    w=next(w for w in plan['mirage_windows'] if w['window'][1]<0)
    sheet=Drawing(760,492)
    sheet.text(20,15,f'Mirage   /   3v3   /   seed {plan["seed"]}',23,bold=True)
    sheet.text(20,51,'Dal bivio di mid alla finestra e alla strada laterale',18)
    xmin=-3
    xmax=max(p[0] for p in w['flank'])+1.5
    ymin=w['connector'][0][1]-3
    ymax=w['window'][1]+3
    scale=min(700/(xmax-xmin),305/(ymax-ymin))
    def proj(p):
        return (30+(p[0]-xmin)*scale,87+(p[1]-ymin)*scale)
    for solid in sorted(plan['solids'],key=lambda s:min(p[2] for p in s['corners'])):
        corners=solid['corners']
        lo=min(p[2] for p in corners);hi=max(p[2] for p in corners)
        if lo>3.55 or hi<0:continue
        poly=clipped_footprint(corners,xmin,xmax,ymin,ymax)
        if poly:
            sheet.polygon([proj(p) for p in poly], '#a69b8b' if hi>2.8 else '#ddcbb2','#968d80',.8)
    for route in plan['routes']:
        if route['kind']!='crossing':continue
        segment=[]
        for v in route['points']:
            if xmin<=v[0]<=xmax and ymin<=v[1]<=ymax:segment.append(proj(v))
            else:
                sheet.line(segment,'#7894a5',2);segment=[]
        sheet.line(segment,'#7894a5',2)
    draw_mirage_window(sheet,w,proj)
    for label,point,dx,dy in (('Bivio',w['connector'][0],-12,-22),('Mid',w['mid'],-38,7),
            ('Finestra +1,8 m',w['window'],10,12),('Fianco',w['flank'][-1],-44,-21)):
        x,y=proj(point)
        sheet.text(x+dx,y+dy,label,15,bold=True)
    sheet.line([(22,417),(22+2*scale,417)],'#344650',3)
    sheet.text(29+2*scale,409,'2 m',14)
    sheet.text(20,445,'Verde · percorso del connettore     Rosa · visuale su mid',17)
    sheet.text(20,472,'Pianta dal lato Alpha. Le coperture superiori sono omesse.',14)
    sheet.save(output/f'MiddleEasternAlleys-seed{plan["seed"]}-finestra')


def dust_door_detail(plan, output):
    sheet=Drawing(720,434)
    sheet.text(16,12,f'Dust II   /   {plan["team_size"]}v{plan["team_size"]}   /   seed {plan["seed"]}',23,bold=True)
    north=[d for d in plan['dust_doors'] if d['path'][2][1]<0]
    scale=19
    for index,title in enumerate(('Mid · visuale sull’incrocio','Long · due soglie sfalsate')):
        doors=[d for d in north if (d['kind']=='mid')==(index==0)]
        samples=[d['path'][2] for d in doors]
        cx=sum(p[0] for p in samples)/len(samples)
        cy=sum(p[1] for p in samples)/len(samples)+(.9 if index==0 else 0)
        def project(p):
            return (180+index*360+(p[0]-cx)*scale,223+(p[1]-cy)*scale)
        def inside(p):
            return abs(p[0]-cx)<8.7 and abs(p[1]-cy)<7.5
        sheet.text(16+index*360,52,title,18,bold=True)
        for solid in plan['solids']:
            corners=solid['corners']
            if min(p[2] for p in corners)>samples[0][2]+1 or max(p[2] for p in corners)<samples[0][2]-.8:continue
            if max(p[0] for p in corners)<cx-8.7 or min(p[0] for p in corners)>cx+8.7:continue
            if max(p[1] for p in corners)<cy-7.5 or min(p[1] for p in corners)>cy+7.5:continue
            polygon=clipped_footprint(corners,cx-8.7,cx+8.7,cy-7.5,cy+7.5)
            if polygon:sheet.polygon([project(p) for p in polygon],'#b4a794','#897b69',1)
        for route in plan['routes']:
            if route['kind'] not in ('cross_alley','crossing'):continue
            segment=[]
            for p in route['points']:
                if inside(p):segment.append(project(p))
                elif segment:
                    sheet.line(segment,'#64a6a0',2);segment=[]
            sheet.line(segment,'#64a6a0',2)
        draw_dust_doors(sheet,doors,project,True)
    sheet.line([(20,390),(20+scale*2,390)],'#35444a',3)
    sheet.text(64,382,'2 m',14)
    sheet.text(16,408,'Marrone · ante     Verde · percorso del giocatore     Tratteggio rosa · vista Mid',15)
    sheet.save(output/f'MiddleEasternAlleys-seed{plan["seed"]}-porte')


def alley_report(plans, output):
    n=plans[0]['team_size']
    scale=min(min(445/p['dimensions_m'][0],390/p['dimensions_m'][1]) for p in plans)
    descriptions={
        'Dust II':'La via bassa presenta un tratto più rettilineo. Sul lato opposto si guadagna quota prima di rientrare verso il centro. Lo spiraglio delle Mid Doors guarda il vicolo trasversale. Sulla via lunga due portoni sfalsati racchiudono uno spazio di attesa. Il tunnel longitudinale offre una terza traversata coperta.',
        'Mirage':'Tre strade raggiungono il centro. Quella di mezzo resta bassa, i fianchi salgono e i vicoli trasversali permettono di cambiare strada. Il sottopasso collega i due lati del quartiere.',
        'Monastery':'Dalla strada centrale si sale al chiostro. Il padiglione copre il tratto di mezzo e lascia aperti gli ingressi. Entrambi i vicoli laterali aggirano la corte a quota inferiore. Il contorno tratteggiato color terra delimita il chiostro.'
    }
    if any(p.get('monastery_porticos') for p in plans):
        descriptions['Monastery']+=' Sotto ciascun portico a L si arriva a un bivio coperto. Da lì si può entrare nel chiostro, proseguire verso il vicolo o salire al tetto. Una seconda scala riporta al vicolo trasversale.'
    depth=5*math.ceil(max(p["dimensions_m"][1] for p in plans)/10)
    groups=[(name,[p for p in plans if p['alley_family']==name]) for name in descriptions]
    groups=[g for g in groups if g[1]]
    overview=Drawing(620*len(groups),735)
    overview.text(24,18,f'Alleys  /  {n} contro {n}',32,bold=True)
    overview.text(24,65,'Quote e percorsi · scala comune · griglia di 5 m',20)
    sections=[]
    for col,(name,items) in enumerate(groups):
        card(overview,items[0],col*620,102,620,623,scale)
        figures=[]
        distances=[]
        for plan in items:
            stem=f'MiddleEasternAlleys-seed{plan["seed"]}'
            thumb=Drawing(620,630)
            card(thumb,plan,0,0,620,625,scale)
            thumb.image.resize((620,630),Image.Resampling.LANCZOS).save(output/f'{stem}-scala.png')
            station=-.14*plan['dimensions_m'][1]
            streets=alley_streets(plan)
            samples=[min(path,key=lambda p:abs(p[1]-station)) for path in streets]
            lengths=[sum(math.dist(a[:2],b[:2]) for a,b in zip(path,path[1:]) if a[1]<0 and b[1]<=0) for path in streets]
            distances.append(lengths)
            heights=' · '.join(f'{p[2]-1:+.1f} m' for p in samples)
            if 'cloister_bounds' in plan:
                lo,hi=plan['cloister_bounds']
                detail=f'Chiostro {hi[0]-lo[0]:g} × {hi[1]-lo[1]:g} m a +{lo[2]:.1f} m'
                at_mid=[min(path,key=lambda point:abs(point[1]))[2]-1 for path in streets]
                detail+=' · quote a metà campo ' + ' / '.join(f'{z:+.1f}' for z in at_mid) + ' m'
            else:
                tunnel=next(r['points'] for r in plan['routes'] if r['kind']=='lower')
                detail=f'Fondo del tunnel {min(p[2] for p in tunnel)-1:.1f} m'
            if plan.get('monastery_porticos'):
                portico_detail(plan,output)
                detail+=f'<br><a href="{stem}-portici.svg">Ingrandisci portico, tetto e scale</a>'
            if plan.get('mirage_windows'):
                mirage_detail(plan,output)
                detail+=f'<br><a href="{stem}-finestra.svg">Ingrandisci finestra e connettore</a>'
            if plan.get('dust_doors'):
                dust_door_detail(plan,output)
                detail+=f'<br><a href="{stem}-porte.svg">Ingrandisci Mid e Long</a>'
            figures.append(f'<figure><a href="{stem}.svg"><img loading="lazy" src="{stem}-scala.png" alt="{name}, pianta del seed {plan["seed"]}"></a>'
                           f'<figcaption>{alley_section(streets,depth,station)}Sezione da ovest a est a {abs(station):.1f} m dal centro, lato Alpha<br><strong>{heights}</strong>'
                           f'<br>{detail}</figcaption></figure>')
        summary=' · '.join(f'{median(lane):.1f} m' for lane in zip(*distances))
        door_example=''
        if items[0].get('monastery_porticos'):
            stem=f'MiddleEasternAlleys-seed{items[0]["seed"]}-portici'
            door_example=f'<a href="{stem}.svg"><img style="max-width:900px" src="{stem}.png" alt="Portico a L e tetto su due piante alla stessa scala"></a>'
        if items[0].get('mirage_windows'):
            stem=f'MiddleEasternAlleys-seed{items[0]["seed"]}-finestra'
            door_example=f'<a href="{stem}.svg"><img style="max-width:760px" src="{stem}.png" alt="Bivio protetto, connettore e visuale su mid"></a>'
        if items[0].get('dust_doors'):
            door_stem=f'MiddleEasternAlleys-seed{items[0]["seed"]}-porte'
            door_example=(f'<a href="{door_stem}.svg"><img style="max-width:720px" src="{door_stem}.png" '
                          'alt="A sinistra le Mid Doors con la visuale verso l’incrocio, a destra lo sfalsamento dei due portoni di Long"></a>')
        sections.append(f'<section id="{name.lower().replace(" ", "-")}"><h2>{name} · {len(items)} mappe</h2><p>{descriptions[name]}</p>'
                        f'{door_example}'
                        f'<p>Dalla corte Alpha alla metà campo, le lunghezze mediane delle strade, da ovest a est, sono <strong>{summary}</strong>. '
                        f'Le distanze seguono le svolte dei percorsi in pianta.</p><div class="grid">{"".join(figures)}</div></section>')
    overview.save(output/f'overview-{n}v{n}')
    (output/'index.html').write_text(f'''<!doctype html><html lang="it"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Alleys · percorsi e quote</title><style>
*{{box-sizing:border-box}}body{{font:17px/1.5 system-ui;background:#f7f6f1;color:#243440;margin:2rem auto;max-width:1400px;padding:0 1.2rem}}
h1,h2{{line-height:1.15}}figcaption svg{{display:block;width:100%;margin-bottom:.55em;font:12px system-ui;fill:#40515b}}p{{max-width:88ch}}a{{color:#175d68}}img{{display:block;width:100%;height:auto}}
.grid{{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,345px),1fr));gap:1.2rem}}figure{{margin:0;border:1px solid #bdc8c5}}figcaption{{padding:.7rem .9rem}}section{{margin:3rem 0}}.key{{display:inline-block;padding:0 .4em;color:#202d32}}
</style><h1>Alleys · {n} contro {n}</h1>
<p>{len(plans)} quartieri generati in Unreal. Il budget per mappa è di {plans[0]['target_area_m2']:.0f} m². Le miniature sono alla stessa scala. Apri una pianta per ingrandirla.</p>
<p>Il colore del terreno indica la quota rispetto al livello zero del generatore.
<span class="key" style="background:#adcbda">sotto −0,2 m</span> <span class="key" style="background:#f4efdc">fino a +0,6 m</span>
<span class="key" style="background:#e9cd94">fino a +1,4 m</span> <span class="key" style="background:#d1aa6e">oltre +1,4 m</span>.</p>
<p>Le strade principali hanno ciascuna un colore. I cerchi segnano la sezione misurata sul lato Alpha. Sotto ciascuna pianta il profilo mostra come le strade scendono o salgono avvicinandosi al centro. La verticale tratteggiata indica la sezione. Le quote sono stimate dai percorsi della capsula, sottraendo il metro di altezza nominale del suo centro.
Il turchese unisce le strade, il viola tratteggiato segue il tunnel e l’azzurro scuro indica gli accessi ai tetti.</p>
<a href="overview-{n}v{n}.svg"><img src="overview-{n}v{n}.png" alt="Confronto alla stessa scala"></a>
{''.join(sections)}<p>Riferimenti di Valve per la distinzione fra percorsi lunghi, corti e sotterranei e per il rapporto fra centro e posizione rialzata.
<a href="https://www.counter-strike.net/dust2">Dust II</a> · <a href="https://blog.counter-strike.net/2014/07/9892/">Mirage</a> · <a href="https://steamcommunity.com/sharedfiles/filedetails/?id=125440154">Monastery</a>.</p></html>''')


def killhouse_detail(plan, output):
    side=plan['classrooms'][0]
    diagram=Drawing(1020,685)
    diagram.text(26,18,f"Killhouse 3v3   /   Seed {plan['seed']}",26,bold=True)
    diagram.text(26,55,"Dall’ingresso dell’aula al centro del capannone",18)
    # Crop the playable south half around its classroom, yard and tower.
    left,right,bottom,top=-23,23,-24,6
    scale=14.5
    def xy(v):
        return (26+(v[0]-left)*scale,112+(v[1]-bottom)*scale)
    def footprint(points,fill,outline=None):
        clipped=points
        for axis,limit,sign in ((0,left,1),(0,right,-1),(1,bottom,1),(1,top,-1)):
            vertices=[]
            for a,b in zip(clipped,clipped[1:]+clipped[:1]):
                ain=sign*(a[axis]-limit)>=0
                bin_=sign*(b[axis]-limit)>=0
                if ain:vertices.append(a)
                if ain!=bin_:
                    t=(limit-a[axis])/(b[axis]-a[axis])
                    vertices.append(tuple(a[k]+t*(b[k]-a[k]) for k in range(2)))
            clipped=vertices
        if len(clipped)>=3:diagram.polygon([xy(p) for p in clipped],fill,outline)
    footprint([(left,bottom),(right,bottom),(right,top),(left,top)],'#ebe7dd','#8f9189')
    for deck in plan['upper_decks']:
        outline=deck['outline']
        if min(v[0] for v in outline)<0<max(v[0] for v in outline) and min(v[1] for v in outline)<0<max(v[1] for v in outline):
            footprint(outline,'#d0dddd','#76959b')
        cx,cy,_=side['cargo']
        if min(v[0] for v in outline)<cx<max(v[0] for v in outline) and min(v[1] for v in outline)<cy<max(v[1] for v in outline):
            footprint(outline,'#ac8263','#7a5c46')
    for roof in side['roof']:
        footprint(roof,'#d2e4cd','#8eae88')
    for solid in plan['solids']:
        pts=solid['corners']
        if min(v[2] for v in pts)<=.65<=max(v[2] for v in pts):
            footprint(hull(pts),'#7b766d')
    def line(points,colour,dashed=False):
        diagram.line([xy(v) for v in points],colour,3,dash=dashed)
    fork=side['fork']
    outer,inner=side['doors']
    line([side['entry'],fork,outer],'#357545')
    line([fork,(inner[0],fork[1]),inner],'#357545')
    line([side['wall'],side['mid']],'#175f97',True)
    for name,col in [('outer_ray','#bb5b21'),('inner_ray','#7b4f96')]:
        line(side[name],col,True)
        for v in side[name]:diagram.circle(*xy(v),3.5,col)
    for name,label,col in [('fork','B','#357545'),('wall','M','#175f97'),('mid','C','#175f97')]:
        x,y=xy(side[name]);diagram.circle(x,y,10,col);diagram.text(x,y-6,label,13,'#ffffff',True,True)
    x,y=xy(side['cargo'])
    diagram.text(x,y-6,'Container',12,'#302b25',True,True)
    diagram.text(722,112,'Leggere la pianta',20,bold=True)
    for i,(colour,title,detail) in enumerate([
            ('#357545','B   Bivio sotto la tettoia','Il verde chiaro indica il tetto.'),
            ('#175f97','M → C   Dal muretto al centro','Visuale sopra il riparo basso.'),
            ('#bb5b21','Torre → uscita sul fianco','Prima posizione sulla torre.'),
            ('#7b4f96','Torre → uscita interna','Seconda posizione sulla torre.')]):
        diagram.text(722,163+80*i,title,17,colour,True)
        diagram.text(722,188+80*i,detail,15)
    diagram.text(722,498,'Grigio azzurro   torre',15)
    diagram.line([(28,587),(28+5*scale,587)],'#394544',3)
    diagram.text(37+5*scale,578,'5 m',15)
    diagram.text(26,623,'Dettaglio di una metà. La squadra opposta trova la stessa disposizione ruotata di 180°.',17)
    diagram.save(output/f"Killhouse-seed{plan['seed']}-aula")


def sugarcane_detail(plan,output):
    sides=plan['sugar_sides']
    near=sides[0]
    w,h,_=plan['dimensions_m']
    sheet=Drawing(1060,750)
    sheet.text(26,18,f"Sugarcane 3v3   /   Seed {plan['seed']}",26,bold=True)
    sheet.text(26,55,f"{w:g} × {h:g} m    ·    {plan['area_m2']:.0f} m²    ·    ponte a +{plan['sugar_bridge'][2][2]:g} m",17)
    sheet.text(26,100,'Pianta completa',20,bold=True)
    sheet.text(518,100,'Dal cortile al ponte',20,bold=True)
    def draw(bounds,area,detail):
        x0,y0,x1,y1=bounds
        sx,sy,sw,sh=area
        scale=min(sw/(x1-x0),sh/(y1-y0))
        def xy(v):
            return sx+(sw-scale*(x1-x0))/2+(v[0]-x0)*scale,sy+(sh-scale*(y1-y0))/2+(y1-v[1])*scale
        def poly(pts,fill,stroke=None):
            # The exported solids in this plan are clipped before drawing the enlargement.
            vertices=[v[:2] for v in pts]
            for axis,limit,sign in ((0,x0,1),(0,x1,-1),(1,y0,1),(1,y1,-1)):
                clipped=[]
                for a,b in zip(vertices,vertices[1:]+vertices[:1]):
                    keep=sign*(a[axis]-limit)>=0
                    if keep:clipped.append(a)
                    if keep!=(sign*(b[axis]-limit)>=0):
                        t=(limit-a[axis])/(b[axis]-a[axis])
                        clipped.append(tuple(a[k]+t*(b[k]-a[k]) for k in range(2)))
                vertices=clipped
            if len(vertices)>=3:sheet.polygon([xy(v) for v in vertices],fill,stroke)
        def line(route,colour,dash=False):
            sheet.line([xy(v) for v in route],colour,2 if not detail else 3,dash=dash)
        poly([(x0,y0),(x1,y0),(x1,y1),(x0,y1)],'#f1eee7','#8a8982')
        for side in sides:
            poly(side['yard'],'#e5ecd8')
        for solid in plan['solids']:
            pts=solid['corners']
            if min(v[2] for v in pts)<=.65<=max(v[2] for v in pts):poly(hull(pts),'#91897c')
        for side in sides:
            poly(side['press'],'#a3754e','#775136')
            poly(side['canopy'],'#c4d7b8','#61805e')
        for deck in plan['upper_decks']:
            poly(deck['outline'],'#d6e3e5','#91aab0')
        poly(plan['sugar_bridge'],'#a7cbd5','#567f89')
        for side in ([near] if detail else sides):
            line([side['entry'],side['fork']],'#477451')
            for branch in side['branches']:
                line(branch,'#477451')
            line(side['conveyor'],'#287d91')
            line(side['gap_ray'],'#a64b35',True)
            for v,letter,col in [(side['fork'],'B','#42694a'),(side['return'][1],'R','#695773'),
                                  (side['gap_ray'][0],'P','#296d85'),(side['gap_ray'][1],'V','#9c4d31')]:
                x,y=xy(v);sheet.circle(x,y,9 if detail else 4,col)
                if detail:sheet.text(x,y-6,letter,12,'#ffffff',True,True)
        if not detail:
            for spawn in plan['spawns']:
                sheet.circle(*xy(spawn['point']),2,'#245787' if spawn['team']==0 else '#b65b27')
        sheet.line([(sx,sy+sh+16),(sx+5*scale,sy+sh+16)],'#354947',2)
        sheet.text(sx+5*scale+6,sy+sh+9,'5 m',12)
    draw((-w/2,-h/2,w/2,h/2),(24,137,457,447),False)
    draw((-21,near['fork'][1]-3.5,9,4),(516,137,515,447),True)
    sheet.text(26,638,'B   Bivio coperto',17,'#42694a',True)
    sheet.text(239,638,'R   Rientro basso',17,'#695773',True)
    sheet.text(472,638,'P   Ponte',17,'#296d85',True)
    sheet.text(616,638,'V   Varco fra le presse',17,'#9c4d31',True)
    sheet.text(26,682,'In verde chiaro i cortili scoperti, in marrone le presse. Il tratteggio indica una visuale verificata in Unreal.',16)
    sheet.text(26,711,'In azzurro le passerelle. La linea blu segue il nastro dal cortile alla quota del ponte.',16)
    sheet.save(output/f"Sugarcane-seed{plan['seed']}-cortile")


def fire_report(plans, output):
    descriptions={
        'Killhouse': 'Dalla base si sceglie tra un’aula a L con bivio coperto e un piazzale con container trasversale. Il muretto guarda il centro. Le due linee dalla torre indicano da dove si vede ciascuna uscita.',
        'Sugarcane': 'Dal cortile il nastro porta sul ponte fra due presse sfalsate. Il portone laterale riporta al reparto a terra, dietro la schermatura.'
    }
    patterns=('ponte centrale', 'due ponti interni', 'anello con ponti alle estremità',
              'due attraversamenti a gomito', 'raccordi sfalsati', 'attraversamenti a S',
              'torre con due scale opposte')
    scale=min(min(347/p['dimensions_m'][0],345/p['dimensions_m'][1]) for p in plans)
    def levels(sheet,plan,x,y,upper):
        w,h,_=plan['dimensions_m']
        def proj(v):
            return (x+180+v[0]*scale,y+178+v[1]*scale)
        sheet.polygon([proj(v) for v in [(-w/2,-h/2),(w/2,-h/2),(w/2,h/2),(-w/2,h/2)]],'#efe9db','#797669',1)
        for solid in plan['solids']:
            pts=solid['corners']
            if min(p[2] for p in pts)>.65 or max(p[2] for p in pts)<.65:continue
            sheet.polygon([proj(p) for p in hull(pts)],'#e3ddcf' if upper else '#8b8172')
        if upper:
            for deck in plan['upper_decks']:
                sheet.polygon([proj(p) for p in deck['outline']],'#cadfdf','#779a9a',.7)
            for p in plan['high_ladders']:
                sheet.circle(*proj(p),3.5,'#a45320')
        else:
            for spawn in plan['spawns']:
                sheet.circle(*proj(spawn['point']),2.2,'#2668a2' if spawn['team']==0 else '#c07033')
        for route in plan['routes']:
            if route['kind']==('crossing' if upper else 'hall_flank'):
                sheet.line([proj(p) for p in route['points']],'#167781' if upper else '#28724f',2)
    pages=[]
    ordered=sorted(plans,key=lambda p:p['seed'])
    families=[f for f in descriptions if any(p['fire_family']==f for p in plans)]
    overview=Drawing(770,488*len(families))
    for j,f in enumerate(families):
        items=[p for p in ordered if p['fire_family']==f]
        cards=[]
        heights=[]
        for i,plan in enumerate(items):
            stem=f'FireTraining-seed{plan["seed"]}'
            crossing=next(r for r in plan['routes'] if r['kind']=='crossing')
            height=crossing['points'][0][2]-1
            heights.append(height)
            w,h,_=plan['dimensions_m']
            title=f'{f}   /   seed {plan["seed"]}   /   {w:g} × {h:g} m   /   {plan["area_m2"]:.0f} m²'
            fig=Drawing(770,488)
            for sheet,dy in [(fig,0)]+([(overview,488*j)] if i==0 else []):
                sheet.text(20,dy+12,title,23,bold=True)
                sheet.text(20,dy+55,'Piano terra',16,bold=True)
                sheet.text(397,dy+55,f'Percorso alto   +{height:g} m',16,bold=True)
                levels(sheet,plan,10,dy+82,False)
                levels(sheet,plan,390,dy+82,True)
                sheet.line([(24,dy+451),(24+5*scale,dy+451)],'#334d4c',2)
                sheet.text(31+5*scale,dy+445,'5 m',12)
                sheet.text(103,dy+444,'Verde  percorsi a terra     Turchese  attraversamenti in quota     Ocra  scale a pioli',14)
            fig.save(output/(stem+'-livelli'))
            preview=stem+'-livelli'
            caption='Piante dei due livelli'
            detail=''
            if plan.get('classrooms'):
                killhouse_detail(plan,output)
                preview=f'Killhouse-seed{plan["seed"]}-aula'
                caption='Aula, piazzale e visuali dalla torre'
                detail=f'<a href="{stem}-livelli.svg">Confronta piano terra e torre</a><br>'

            if plan.get('sugar_sides'):
                sugarcane_detail(plan,output)
                preview=f'Sugarcane-seed{plan["seed"]}-cortile'
                caption='Cortile, nastro e visuale dal ponte'
                detail=f'<a href="{stem}-livelli.svg">Pianta dei due livelli</a><br>'
            pattern=patterns[plan['catwalk_variant']]
            zones=len(plan['spawn_zones'])//2
            cards.append(f'<figure><a href="{preview}.svg"><img loading="lazy" src="{preview}.png" alt="{caption} del seed {plan["seed"]}"></a><figcaption>{pattern.capitalize()} · zone di spawn per squadra: {zones}<br>{detail}<a href="{stem}.svg">Pianta completa · seed {plan["seed"]}</a></figcaption></figure>')
        area=[p['area_m2'] for p in items]
        summary=f"Superficie da {min(area):.0f} a {max(area):.0f} m² · quota del percorso principale da {min(heights):g} a {max(heights):g} m."
        if f=='Sugarcane' and all(p.get('sugar_sides') for p in items):
            summary+=" Su ogni mappa Unreal verifica la copertura dei due bivi, la visuale dal ponte al varco e la schermatura dei rientri bassi e degli spawn."
        pages.append(f'<section><h2>{f} · {len(items)} mappe</h2><p>{descriptions[f]}</p><p>{summary}</p><div>{"".join(cards)}</div></section>')
    n=plans[0]['team_size']
    overview.save(output/f'overview-{n}v{n}')
    overview_label='Piano terra e percorsi in quota' if len(families)==1 else 'Confronto diretto fra le famiglie'
    (output/'index.html').write_text(f'''<!doctype html><html lang="it"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Fire Training · confronto 3v3</title><style>
body{{font:17px/1.5 system-ui;color:#253b42;background:#f7f6f1;max-width:1500px;margin:2rem auto;padding:0 1rem}}section div{{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,540px),1fr));gap:1.2rem}}figure{{margin:0;border:1px solid #bcb6a9}}img{{width:100%;display:block}}a{{color:#226761}}figcaption{{padding:.5rem 1rem}}
</style><h1>Fire Training · {n} contro {n}</h1><p>{len(plans)} mappe generate in Unreal. Il budget è di {plans[0]['target_area_m2']:.0f} m² per mappa. Le piante mostrano le due quote alla stessa scala. I punti blu e arancio a terra sono gli spawn.</p><p><a href="overview-{n}v{n}.svg">{overview_label}</a></p>{"".join(pages)}<p>Riferimenti di progetto · <a href="https://blog.activision.com/call-of-duty/2019-10/Call-of-Duty-Mobile-Map-Snapshot-Killhouse">Killhouse, Activision</a> · <a href="https://steamcommunity.com/sharedfiles/filedetails/?id=125440847">Sugarcane, Valve</a></p></html>''')


def town_report(plans,output):
    descriptions={
        'Chinatown':'Dal mercato si raggiunge la strada centrale passando tra i banchi sfalsati. Le botteghe attraversabili e la galleria coperta offrono un secondo ingresso.',
        'Inferno':'Banana piega attorno al muro del cortile e passa sotto un arco. Gli appartamenti attraversabili sbucano sulla strada centrale scoperta.'
    }
    scale=min(min(440/p['dimensions_m'][0],390/p['dimensions_m'][1]) for p in plans)
    groups={f:sorted((p for p in plans if p['town_family']==f),key=lambda p:p['seed']) for f in descriptions}
    families=[f for f,items in groups.items() if items]
    sheet=Drawing(640*len(families),750)
    for i,f in enumerate(families):
        card(sheet,groups[f][0],640*i,0,640,660,scale)
    sheet.text(25,667,'Ocra   mercato / Banana',18,color='#a5511b',bold=True)
    sheet.text(310,667,'Blu   botteghe / appartamenti',18,color='#206d89',bold=True)
    sheet.text(25,706,'Verde   altri percorsi a terra     ·     Punti blu e arancio   spawn     ·     Punto viola   centro',16)
    sheet.save(output/'overview-3v3')
    sections=[]
    for family in families:
        cards=[]
        for plan in groups[family]:
            stem=f'Town-seed{plan["seed"]}'
            cards.append(f'<figure><a href="{stem}.svg"><img loading="lazy" src="{stem}.png" alt="{family}, seed {plan["seed"]}"></a><figcaption>Seed {plan["seed"]} · {plan["area_m2"]:.0f} m² calpestabili</figcaption></figure>')
        sections.append(f'<section><h2>{family} · {len(cards)} mappe</h2><p>{descriptions[family]}</p><div>{"".join(cards)}</div></section>')
    (output/'index.html').write_text(f'''<!doctype html><html lang="it"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Town 3v3 · Chinatown e Inferno</title><style>
body{{background:#f7f6f1;color:#253b42;font:17px/1.5 system-ui;max-width:1450px;margin:2rem auto;padding:0 1rem}}section div{{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,390px),1fr));gap:1rem}}figure{{margin:0;border:1px solid #c6cbc6}}img{{width:100%;display:block}}figcaption{{padding:.4rem 1rem}}a{{color:#236981}}</style>
<h1>Town 3v3</h1><p>{len(plans)} mappe generate in Unreal · obiettivo {plans[0]['target_area_m2']:.0f} m² calpestabili per mappa. In ocra i percorsi esterni caratteristici, in blu gli interni attraversabili. I punti blu e arancio indicano le posizioni di spawn.</p><a href="overview-3v3.svg">Confronto alla stessa scala</a><p>Il controllo fisico percorre le strade e gli interni con la capsula di un giocatore in piedi. Verifica la copertura al centro, la curva di Banana e la schermatura degli spawn.</p>{"".join(sections)}<p>Riferimenti di progetto · <a href="https://store.steampowered.com/app/594970/">Chinatown, Activision</a> · <a href="https://www.counter-strike.net/inferno/">Inferno, Valve</a></p></html>''')


def canal_polygons(plan):
    for vertices in plan.get('canal', []):
        if len(vertices) == 2:  # Earlier native exports store axis-aligned bounds.
            a, b = vertices
            yield [a, (b[0], a[1]), b, (a[0], b[1])]
        else:
            yield vertices


def ruins_radar(plans, output):
    """Compare all requested seeds at one scale."""
    plans = sorted(plans, key=lambda p: bool(p.get('dry_street')))
    width, height = 490, 600
    columns = min(3, len(plans))
    radar = Drawing(width*columns, height*((len(plans)+columns-1)//columns))
    scale = min(min(416/p['dimensions_m'][0], 415/p['dimensions_m'][1]) for p in plans)
    for index, plan in enumerate(plans):
        courts = len(plan['inaccessible_ground'])-4  # Four polygons cut out the perimeter.
        family = f"{courts} corti · {plan['ruins_family']}"
        if 'river_angle' in plan:
            family += f" · {plan['river_angle']:+.1f}°"
        left, top = index%columns*width, index//columns*height
        ox, oy = left+width/2, top+315
        def point(v):
            return ox+v[0]*scale, oy-v[1]*scale
        radar.text(left+20, top+17, family, 22, bold=True)
        excluded = 100*(1-plan['area_m2']/plan['gross_area_m2'])
        radar.text(left+20, top+51, f"Seed {plan['seed']}  ·  {plan['team_size']}v{plan['team_size']}  ·  {excluded:.0f}% escluso", 16)
        radar.polygon([(left+10,top+85),(left+width-10,top+85),(left+width-10,top+548),(left+10,top+548)], '#172222')
        x, y = (v/2 for v in plan['dimensions_m'][:2])
        radar.polygon([point(v) for v in [(-x,-y),(x,-y),(x,y),(-x,y)]], '#99ad7a')
        for poly in plan['inaccessible_ground']:
            radar.polygon([point(v) for v in poly], '#172222')
        for poly in canal_polygons(plan):
            radar.polygon([point(v) for v in poly], '#65afc1')
        if plan.get('dry_street'):
            radar.polygon([point(v) for v in plan['dry_street']], '#d5bba1', '#624c43')
        for solid in plan['solids']:
            corners = solid['corners']
            if min(v[2] for v in corners)>1.8 or max(v[2] for v in corners)<.9:
                continue
            radar.polygon([point(v) for v in hull(corners)], '#505d4b')
        for route in plan['routes']:
            if route['kind']=='ramp':
                radar.line([point(v) for v in route['points']], '#d2ac78', max(4,scale*2))
        if plan.get('canal_tunnel'):
            for solid in plan['solids']:
                corners = solid['corners']
                if abs(min(v[2] for v in corners)-2.45)<.01 and abs(max(v[2] for v in corners)-2.80)<.01:
                    radar.polygon([point(v) for v in hull(corners)], '#885f75')
            radar.line([point(v) for v in plan['canal_alley_route']], '#fff5dc', 2)
        for zone in plan['spawns']:
            radar.circle(*point(zone['point']), 1.7, '#365fa1' if zone['team']==0 else '#b55138')
        caption = 'Beige · terreno asciutto   Viola · cunicolo   Bianco · percorso' if plan.get('dry_street') else 'Azzurro · canale aperto    Ocra · ponte'
        if plan.get('canal_tunnel') and not plan.get('dry_street'):
            caption = 'Azzurro · acqua    Bianco · vicolo    Viola · cunicolo'
        radar.text(left+20, top+564, caption, 15)
    radar.save(output/'ruins-radar')
    dry_plans = [p for p in plans if p.get('dry_street')]
    if dry_plans:
        ruins_dry_detail(dry_plans, output)


def ruins_dry_detail(plans, output):
    width, height = 420, 190
    cols = min(3, len(plans))
    sheet = Drawing(width*cols, height*math.ceil(len(plans)/cols))
    scale = (width-44)/max(2*max(math.hypot(v[0], v[1]) for poly in p['canal'] for v in poly) for p in plans)
    for index, plan in enumerate(plans):
        left, top = index%cols*width, index//cols*height
        a,b,c,d = plan['dry_street']
        length, breadth = math.dist(a,b), math.dist(a,d)
        ux, uy = (b[0]-a[0])/length, (b[1]-a[1])/length
        def point(v):
            return (left+width/2+scale*(v[0]*ux+v[1]*uy),
                    top+114-scale*(-v[0]*uy+v[1]*ux))
        sheet.text(left+14, top+12, f"Seed {plan['seed']} · {length*breadth:.0f} m² asciutti", 20, bold=True)
        for poly in canal_polygons(plan):
            sheet.polygon([point(v) for v in poly], '#65afc1')
        sheet.polygon([point(v) for v in (a,b,c,d)], '#d5bba1')
        for solid in plan['solids']:
            vs = solid['corners']
            if not all(abs(v[0]*ux+v[1]*uy)<length/2+3.2 and
                       abs(-v[0]*uy+v[1]*ux)<breadth/2+1.5 for v in vs):
                continue
            low, high = min(v[2] for v in vs), max(v[2] for v in vs)
            if abs(low-2.30)<.01 and abs(high-2.60)<.01:
                sheet.polygon([point(v) for v in hull(vs)], '#d2ac78')
            elif low<1.0 and high>1.0:
                sheet.polygon([point(v) for v in hull(vs)], '#625749')
        sheet.polygon([point(v) for v in plan['canal_tunnel']], '#885f75')
        sheet.line([point(v) for v in plan['canal_alley_route']], '#fff5dc', 3)
    sheet.save(output/'ruins-dry-detail')


def classic_levels(plan, output):
    """Two slices at the same scale, including the actual overlapping floors."""
    d = Drawing(1600, 960)
    n = plan['team_size']
    d.text(45, 28, f"Alleys Classic   /   {n} contro {n}   /   seed {plan['seed']}", 31, bold=True)
    d.text(1280, 34, f"{plan['area_m2']:,.0f} m² di impronta".replace(',', ' '), 22)
    scale = 715 / max(plan['dimensions_m'][:2])
    keys = [('mid', 'Centro', '#b35e24'), ('long', 'Via lunga', '#b63754'),
            ('upper', 'Via corta', '#11649a'), ('tunnel', 'Tunnel', '#6846ad'),
            ('stairs', 'Scale', '#007d67'), ('ramp', 'Rampe', '#826312')]
    for index, (_, label, color) in enumerate(keys):
        left = 64 + 250 * index
        d.line([(left,905), (left+50,905)], color, 5)
        d.text(left+64, 892, label, 22, color, True)
    for level, name in enumerate(('Strade e tunnel', 'Passaggi e corti a +5,69 m')):
        center = 400 + level*800
        d.text(center, 95, name, 25, bold=True, center=True)
        def project(v):
            return center+scale*v[0], 500+scale*v[1]
        for upper, outlines in enumerate((plan['floors'], [q['outline'] for q in plan['upper_decks']])):
            for poly in outlines:
                zs = [v[2] for v in poly]
                slope = max(zs) > min(zs)
                if level != upper or slope:
                    continue
                fill = '#a7ccdb' if upper else '#aeae98' if min(zs)<0 else '#e4cfad'
                d.polygon(list(map(project, poly)), fill)
        for solid in plan['solids']:
            corners = solid['corners']
            z = 5.69*level + .65
            if min(v[2] for v in corners) < z < max(v[2] for v in corners):
                d.polygon([project(v) for v in hull(corners)], '#ac7144' if solid['material']==3 else '#4c5558')
        # Draw the ramp surface over its sloped foundation on both sheets.
        for poly in plan['floors']:
            zs = [v[2] for v in poly]
            if min(zs)<max(zs) and (not level or max(zs)>0):
                d.polygon(list(map(project, poly)), '#e8be70')
        for route in plan['routes']:
            if route['kind']=='crossing' and (route['points'][0][2]>3)==bool(level):
                d.line(list(map(project,route['points'])), '#11649a' if level else '#816248', 2, not level)
        for kind, _, color in keys:
            for route in plan['routes']:
                if route['kind'] != kind:
                    continue
                points = route['points']
                for a, b in zip(points, points[1:]):
                    if kind!='stairs' and (max(a[2],b[2])<3 if level else min(a[2],b[2])>3):
                        continue
                    d.line([project(a),project(b)], color, 3.5, kind=='tunnel')
        if not level:
            for zone in plan['spawn_zones']:
                x, y = project(zone['center'])
                d.circle(x,y,12,'#233c4d')
                d.text(x,y-7,'Ω' if zone['team'] else 'A',15,'#ffffff',True,True)
        d.line([(center-332,825),(center-332+10*scale,825)],'#293f4b',4)
        d.text(center-332,835,'10 m',16)
    d.save(output/f"Alleys-levels-{plan['seed']}")


def render(plans, output):
    output.mkdir(parents=True,exist_ok=True)
    for plan in plans:
        if plan.get('alleys_classic'):
            classic_levels(plan,output)
        tw,th,_=plan['dimensions_m']
        d=Drawing(1100,1195 if plan["template"]=="Rocky" else 1100)
        card(d,plan,0,0,1100,1070,min(880/tw,820/th))
        d.text(25,1065,'Proiezione del generatore reale · ingombri verticali, tetti omessi · griglia 5 m',17,color='#65727a')
        if plan["template"]=="Rocky":
            rocky_elevation_legend(d,25,1093)
        d.save(output/f'{plan["template"]}-seed{plan["seed"]}')
    if all(p.get('ruins_family') for p in plans):
        ruins_radar(plans,output)
    if all(p.get('town_family') for p in plans):
        town_report(plans,output)
        return
    if all(p.get('fire_family') for p in plans):
        fire_report(plans,output)
        return
    if all(p.get('alley_family') for p in plans):
        alley_report(plans,output)
        return
    if all(p.get('central_family') for p in plans):
        family_report(plans,output)
        return
    first_seed=plans[0]['seed']; selected=[p for p in plans if p['seed']==first_seed]
    districts={p['template'] for p in selected} == DISTRICTS
    columns=2 if districts else 3
    rows=(len(selected)+columns-1)//columns
    legend=1450+max(0,rows-2)*655
    d=Drawing(1860,legend+290); n=plans[0]['team_size']
    d.text(32,22,f'PIANTE {n} VS {n}',36,bold=True)
    d.text(32,69,'Stessa scala per tutti i template · dimensioni effettive del perimetro · griglia 5 m',21,color='#64717a')
    scale=min(min(440/p['dimensions_m'][0],390/p['dimensions_m'][1]) for p in selected)
    for i,plan in enumerate(selected):
        width=1860//columns
        card(d,plan,(i%columns)*width,122+(i//columns)*655,width,635,scale)
    d.text(32,legend,'COME LEGGERE LE PIANTE',21,bold=True)
    if districts:
        legend_items = [('Partenze delle squadre in blu e arancio','#496876'),
                        ('Percorsi a terra in verde','#577849'),
                        ('Passaggio sotto i ponti in viola tratteggiato','#765292'),
                        ('Percorsi in quota in azzurro','#186d84'),
                        ('Contorni chiari per i piani superiori','#617984'),
                        ('Superficie netta al piano stradale','#243440')]
    else:
        legend_items = [('Blu / arancio: possibili punti di spawn','#496876'),('Verde: percorsi principali e passaggi','#6d9462'),('Tratteggio viola: sottopasso','#8a6aa0'),('Tratteggio azzurro: percorsi sui tetti','#4b8c8c'),('Contorni chiari: strutture sopraelevate','#8c9ca7'),('Nero: aree inaccessibili escluse dai m²','#171c20')]
    for j,(label,color) in enumerate(legend_items):
        d.text(32+(j%2)*930,legend+40+(j//2)*36,label,17,color=color)
    if districts:
        d.text(32,legend+170,'Rombi viola per le scale a pioli, linee arancioni per le gradinate. Piante tecniche, tetti omessi.',18)
    else:
        d.text(32,legend+170,'Piante tecniche, tetti omessi.',18)
    d.text(32,legend+202,'Le varianti restano da provare in partita.',18)
    d.text(32,legend+250,f'Generatore Unreal · seed {first_seed} · scala squadra indipendente dal numero di giocatori ammessi',19,color='#64717a')
    d.save(output/f'overview-{n}v{n}')
    for stem,title,identifiers in (
        ('central-fire','CENTRAL BUILDING / FIRE TRAINING',('CentralBuilding','FireTraining')),
    ):
        if not set(identifiers).issubset(p['template'] for p in selected):
            continue
        focused=[next(p for p in selected if p['template']==ident) for ident in identifiers]
        focus=Drawing(1600,1100)
        focus.text(32,22,f'{n} VS {n} · {title}',32,bold=True)
        focus.text(32,66,'Stessa scala · 1000 m² per giocatore previsto · tolleranza ±10% sull’area',21,color='#64717a')
        focus_scale=min(min(620/p['dimensions_m'][0],680/p['dimensions_m'][1]) for p in focused)
        for i,plan in enumerate(focused):
            card(focus,plan,i*800,110,800,950,focus_scale)
        focus.text(32,1071,'Proiezioni native · quote in metri · tetti omessi · blu/arancio: possibili punti di spawn',17,color='#64717a')
        focus.save(output/f'{stem}-{n}v{n}')
    comparisons=[]
    for plan in plans:
        if plan.get('alleys_classic'):
            filename = f"Alleys-levels-{plan['seed']}"
            comparisons.append(f'<h2>Alleys Classic · seed {plan["seed"]}</h2><a href="{filename}.svg"><img src="{filename}.png" alt="Strade e passaggi in quota"/></a>')
    rocky=[p for p in plans if p['template']=='Rocky']
    if len(rocky)>1:
        columns=4 if len(rocky)==7 else 2 if len(rocky)==4 else 3
        rows=(len(rocky)+columns-1)//columns
        comparison=Drawing(columns*620,220+rows*655)
        comparison.text(32,22,f'ROCKY · {n} VS {n}',36,bold=True)
        comparison.text(32,69,'Quote del terreno e percorsi · stessa scala · griglia 5 m',21,color='#64717a')
        scale=min(min(440/p['dimensions_m'][0],390/p['dimensions_m'][1]) for p in rocky)
        for i,plan in enumerate(rocky):
            card(comparison,plan,(i%columns)*620,110+(i//columns)*655,620,635,scale)
        rocky_elevation_legend(comparison,32,105+rows*655)
        filename=f'rocky-{n}v{n}'
        comparison.save(output/filename)
        comparisons.append(f'<h2>Varianti Rocky</h2><a href="{filename}.svg"><img src="{filename}.svg" alt="Confronto quotato delle varianti Rocky"/></a>')
    cards=[]
    for plan in plans:
        f=f'{plan["template"]}-seed{plan["seed"]}'
        tw,th,_=plan['dimensions_m']
        if plan['template'] == 'Twbb':
            tw, th = th, tw
        cards.append(f'<article><h2>{NAMES[plan["template"]]} · {tw:g} × {th:g} m</h2><p>Seed {plan["seed"]} · {n} vs {n} · {plan["area_m2"]:g} m² / obiettivo {plan["target_area_m2"]:g} m² ±10%</p><a href="{f}.svg"><img src="{f}.svg" alt="Pianta quotata"/></a></article>')
    (output/'index.html').write_text(f'<!doctype html><html lang="it"><meta charset="utf-8"><title>Piante {n}vs{n}</title><style>body{{background:{BACKGROUND};color:#243440;font:17px Arial;margin:28px}}main{{display:grid;grid-template-columns:repeat(auto-fit,minmax(440px,1fr));gap:22px}}img{{width:100%}}article{{border:1px solid #cdd2cc;padding:16px}}h1{{margin-bottom:8px}}</style><h1>Piante {n} vs {n}</h1><p>Dimensioni reali in metri. Squadre previste indipendenti dalla capienza. Clicca una pianta per lo SVG.</p><h2>Template · stessa scala</h2><a href="overview-{n}v{n}.svg"><img src="overview-{n}v{n}.svg" alt="Template quotati alla stessa scala"/></a>'+''.join(comparisons)+'<main>'+''.join(cards)+'</main></html>')


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--team-size',type=int,choices=range(1,17),default=2,metavar='1..16')
    p.add_argument('--seeds',nargs='+',type=int,default=[42,73,7919])
    p.add_argument('--verify-seeds',type=int,default=32,help='Verify seeds 0..N-1 plus signed edge cases (max4096)')
    p.add_argument('--reuse',action='store_true',help='Only redraw a previous native export')
    p.add_argument('--output',type=Path)
    p.add_argument('--templates',nargs='+',choices=NAMES,help='Export only these templates')
    p.add_argument('--playability',action='store_true',help='Overlay tactical graph (blue), chokes (magenta) and spawn sight lines (red)')
    args=p.parse_args()
    global PLAYABILITY
    PLAYABILITY=args.playability
    if not 0<=args.verify_seeds<=4096 or any(not -(2**31)<=s<2**31 for s in args.seeds):
        p.error('Seed validation count or signed32 seed out of range')
    folder=ROOT/'Saved/Testing/MapPlans'
    templates=sorted(set(args.templates or []))
    if templates:
        folder=folder/'-'.join(templates)
    folder.mkdir(parents=True,exist_ok=True)
    export=folder/f'plans-{args.team_size}v{args.team_size}.json'
    log=folder/f'generator-{args.team_size}v{args.team_size}.log'
    receipt=folder/f'verified-{args.team_size}v{args.team_size}.json'
    if not args.reuse:
        editor=Path(os.environ.get('UE_ROOT','/Users/Shared/Epic Games/UE_5.9'))/'Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor'
        command=[str(editor),str(ROOT/'RespawnAndRage.uproject'),'/Engine/Maps/Entry','-nullrhi','-nosound','-unattended','-NoSplash','-Multiprocess','-stdout','-FullStdOutLogOutput','-ExecCmds=Automation RunTests EclipseRecoil.Maps.TeamSizing','-TestExit=Automation Test Queue Empty',f'-ERMapPlanTeamSize={args.team_size}','-ERMapPlanSeeds='+','.join(map(str,args.seeds)),f'-ERMapPlanVerifySeeds={args.verify_seeds}']
        # Headless capsule tests have no character meshes. Replaying a
        # warning for every missing socket can time out the export after
        # automation completes. Keep errors and all map diagnostics.
        command.append('-LogCmds=LogSkinnedMeshComp Error')
        if templates:
            command.append('-ERMapPlanTemplates='+','.join(templates))
        verify_physics=(args.team_size==3 and templates==['Town']) or templates in (['Ruins'], ['Twbb'], ['MiddleEasternAlleys'])
        if verify_physics:
            command.append('-ERMapPhysicsSeeds='+','.join(map(str,args.seeds)))
        before=__import__('time').time()
        with log.open('w') as f:
            result=subprocess.run(command,cwd=ROOT,stdout=f,stderr=subprocess.STDOUT,timeout=1200)
        lines=log.read_text(errors='replace')
        print('\n'.join(s for s in lines.splitlines() if 'ER_MAP_' in s or 'Result={' in s or 'LogAutomationController: Error:' in s))
        if result.returncode or 'Result={Fail}' in lines or 'Result={Success} Name={TeamSizing}' not in lines or not export.exists() or export.stat().st_mtime<before:
            raise SystemExit(f'Native generator failed; see {log}')
        if verify_physics and 'Result={Success} Name={TeamSizingPhysics}' not in lines:
            raise SystemExit(f'Physical checks missing; see {log}')
    if not args.reuse:
        receipt.write_text(json.dumps({'policy': 'template-area-density-v32', 'sha256': hashlib.sha256(export.read_bytes()).hexdigest()}))
    elif not receipt.exists() or json.loads(receipt.read_text()).get('policy') != 'template-area-density-v32' or json.loads(receipt.read_text()).get('sha256') != hashlib.sha256(export.read_bytes()).hexdigest():
        raise SystemExit('Native export is not verified; regenerate without --reuse')
    plans=[plan for plan in json.loads(export.read_text()) if plan['template'] in NAMES]
    if args.templates:
        plans=[q for q in plans if q['template'] in args.templates]
    if not plans or any(q['team_size']!=args.team_size for q in plans) or (not args.reuse and {q['seed'] for q in plans} != set(args.seeds)):
        raise SystemExit('Invalid native export')
    if any(not .9*q['target_area_m2']-.01 <= q['area_m2'] <= 1.1*q['target_area_m2']+.01 for q in plans):
        raise SystemExit('Native export violates its template area budget; regenerate')
    output=(args.output or folder/f'{args.team_size}v{args.team_size}').resolve()
    render(plans,output)
    print(output/'index.html')
    print(output/f'overview-{args.team_size}v{args.team_size}.png')

if __name__=='__main__':
    main()
