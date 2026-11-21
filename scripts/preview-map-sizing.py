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
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
NAMES = {'CentralBuilding': 'Central Building', 'MiddleEasternAlleys': 'Vicoli',
         'FireTraining': 'Fire Training', 'Rooms': 'Rooms', 'Village': 'Village', 'Town': 'Town', 'Rocky': 'Rocky'}
NOTES = {'CentralBuilding': 'Edificio centrale: 1 piano + tetto', 'MiddleEasternAlleys': '2 vie, 1 muro centrale, sottopasso',
         'FireTraining': '1 navata lunga e stretta, passerelle locali', 'Rooms': '6 stanze, gallerie e incrocio su 2 quote',
         'Village': '1 blocco, 2 passaggi a gomito + fianchi', 'Town': 'Anello spezzato, corti rientranti e passaggi a L',
         'Rocky': 'Creste, cenge e conca centrale'}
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
    name = village_names[geography] if geography else plan.get('central_family', plan.get('rocky_landform', NAMES[ident]))
    d.text(x+24,y+14,name,26,bold=True)
    area=plan['area_m2']
    dw,dh=(f'{tw:.1f}',f'{th:.1f}') if plan.get('central_family') else (f'{tw:g}',f'{th:g}')
    d.text(x+24,y+49,f'{dw} × {dh} m  |  {area:,.0f} m²'.replace(',', ' '),23,bold=True)
    zone_count=len(plan.get("spawn_zones",[]))//2
    zone_note=f" · {zone_count} zone/squadra" if zone_count else ""
    d.text(x+24,y+81,f'{n} vs {n} · seed {plan["seed"]}{zone_note}',17,color='#64717a')
    ox=x+w/2-tw*scale/2; oy=y+135+(h-240-th*scale)/2
    def p(v):
        return (ox+(v[0]+tw/2)*scale,oy+(v[1]+th/2)*scale)
    outline=([p((tw*.5*math.cos(i*math.tau/128),th*.5*math.sin(i*math.tau/128),0)) for i in range(128)]
             if plan.get('circular') else [(ox,oy),(ox+tw*scale,oy),(ox+tw*scale,oy+th*scale),(ox,oy+th*scale)])
    d.polygon(outline,'#e9e8e0','#697a83',1.3)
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
                height=(heights[k]+heights[k+1]+heights[k+cols]+heights[k+cols+1])/4
                t=height/top
                color=rocky_elevation_color(height-datum) if rocky else '#%02x%02x%02x'%(round(235-45*t),round(234-26*t),round(220-44*t))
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
    for f in plan['floors']:
        d.polygon([p(v) for v in f], '#f5f1e4','#b3ae9d',.7)
    if ident=='CentralBuilding' and plan.get('circular') and not plan.get('central_hill') and plan['hill_height_m']>0:
        hx,hy=p(plan['hill_center'])
        d.text(hx,hy-10,f'COLLINA +{plan["hill_height_m"]:.1f} m',12,color='#72894f',bold=True,center=True)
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
        elif not rocky:
            d.polygon(poly, '#171c20', '#171c20', .8)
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
    crossings_drawn=0
    for route in plan['routes']:
        kind=route['kind']
        if kind=='stairs':
            continue
        color={'connector':'#2b817b','lower':'#7043a2','tunnel':'#7043a2','upper':'#186d84',
               'rock_shelf':'#a96a35','ford':'#26798c','bridge':'#875424','cave':'#9c2f84'}.get(kind,'#6d9462')
        if plan.get('central_family') and kind=='crossing':
            color='#31663a' if crossings_drawn==0 else '#a54b1e'
            crossings_drawn+=1
        d.line([p(v) for v in route['points']],color,3 if kind in ('connector','tunnel','upper') else 1.8,kind in ('lower','tunnel','cave'))
        if family=='Safehouse' and kind=='upper':
            a,b=p(route['points'][-1])
            d.circle(a,b,3.2,'#186d84')
        if kind=='connector':
            cx,cy=p((0,0,0));d.text(cx,cy-20,'PASSAGGIO',11,color=color,bold=True,center=True)
    if plan.get('central_family'):
        for v in plan.get('roof_ladders',[]):
            a,b=p(v)
            d.polygon([(a,b-4),(a+4,b),(a,b+4),(a-4,b)],'#533e84')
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
                d.text(a,b-25 if team==0 else b+10,label,13,color='#17629a' if team==0 else '#ae5726',bold=True,center=True)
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
    d.line([(ox,oy-13),(ox+tw*scale,oy-13)],'#60727c',1)
    for a in (ox,ox+tw*scale):
        d.line([(a,oy-18),(a,oy-8)],'#60727c',1)
    d.text(ox+tw*scale/2,oy-35,f'{dw} m',15,center=True)
    d.text(ox+tw*scale+8,oy+th*scale/2,f'{dh} m',15)
    if 'ground_floor_area_m2' in plan:
        floor=plan['ground_floor_area_m2']
        d.text(x+24,y+h-102,f'Pavimento utile {floor:,.0f} m² · {floor/(tw*th)*100:.0f}% della pianta'.replace(',',' '),15,color='#53636b')
    d.text(x+24,y+h-78,f'Obiettivo {plan["target_area_m2"]:g} m² ±10% · scarto {(area/plan["target_area_m2"]-1)*100:+.1f}%',15,color='#53636b')
    note=NOTES[ident] if n<=2 else 'Vincoli e topologia adattati alla squadra'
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
    elif ident=='FireTraining':
        crossing=next((r for r in plan['routes'] if r['kind']=='crossing'),None)
        top=crossing['points'][0][2]-1 if crossing else 0
        note=f"{plan.get('ground_rooms',0)} stanze interne · {plan.get('ground_covers',0)} coperture · soffitto {plan.get('indoor_height_m',0):g} m · rete a +{top:g} m · "+{0:'passerelle a H',1:'ponti sfalsati',2:'anello sopraelevato',3:'doppi gomiti',4:'raccordi sfalsati',5:'passerella a S'}.get(plan.get('catwalk_variant',0),'')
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
    elif ident=='Rooms':
        shapes={'rectangular':'sale rettangolari','compact':'sale compatte','irregular':'sale sagomate'}
        note=(f'4 stanze · {shapes.get(plan.get("hall_shape"),"sale centrali")}' + (' · passaggio centrale' if plan.get('hall_connection') else ' · sale separate') if plan["rooms"]==4 else f'{plan["rooms"]} stanze · '+('gallerie e incrocio su 2 quote' if plan.get('upper_crossing',True) else 'rete di corridoi al piano terra'))
    elif ident=='Village':
        note=f'{plan["blocks"]} '+('blocco' if plan['blocks']==1 else 'blocchi')+f' · {plan.get("storeys",1)} '+('piano' if plan.get("storeys",1)==1 else 'piani')+f' · {plan.get("ground_cover_pockets",0)} ripari a terra'
        if profile:
            center=elevation(0);base=profile[0][1]
            note+=f' · centro +{center:g} m / basi +{base:g} m'
        else:note+=' · terreno piano'

    d.text(x+24,y+h-55,note,16,color='#53636b')
    d.line([(x+25,y+h-24),(x+25+10*scale,y+h-24)],'#324b59',3)
    d.text(x+35+10*scale,y+h-32,'10 m',14)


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


def render(plans, output):
    output.mkdir(parents=True,exist_ok=True)
    for plan in plans:
        tw,th,_=plan['dimensions_m']
        d=Drawing(1100,1195 if plan["template"]=="Rocky" else 1100)
        card(d,plan,0,0,1100,1070,min(880/tw,820/th))
        d.text(25,1065,'Proiezione del generatore reale · ingombri verticali, tetti omessi · griglia 5 m',17,color='#65727a')
        if plan["template"]=="Rocky":
            rocky_elevation_legend(d,25,1093)
        d.save(output/f'{plan["template"]}-seed{plan["seed"]}')
    if all(p.get('central_family') for p in plans):
        family_report(plans,output)
        return
    first_seed=plans[0]['seed']; selected=[p for p in plans if p['seed']==first_seed]
    rows=(len(selected)+2)//3
    legend=1450+max(0,rows-2)*655
    d=Drawing(1860,legend+290); n=plans[0]['team_size']
    d.text(32,22,f'PIANTE {n} VS {n}',36,bold=True)
    d.text(32,69,'Stessa scala per tutti i template · dimensioni effettive del perimetro · griglia 5 m',21,color='#64717a')
    scale=min(min(440/p['dimensions_m'][0],390/p['dimensions_m'][1]) for p in selected)
    for i,plan in enumerate(selected):
        card(d,plan,(i%3)*620,122+(i//3)*655,620,635,scale)
    d.text(32,legend,'COME LEGGERE LE PIANTE',21,bold=True)
    for j,(label,color) in enumerate([('Blu / arancio: possibili punti di spawn','#496876'),('Verde: percorsi principali e passaggi','#6d9462'),('Tratteggio viola: sottopasso','#8a6aa0'),('Tratteggio azzurro: percorsi sui tetti','#4b8c8c'),('Contorni chiari: strutture sopraelevate','#8c9ca7'),('Nero: aree inaccessibili escluse dai m²','#171c20')]):
        d.text(32+(j%2)*930,legend+40+(j//2)*36,label,17,color=color)
    d.text(32,legend+170,'Piante tecniche, tetti omessi.',18)
    d.text(32,legend+202,'Le varianti restano da provare in partita.',18)
    d.text(32,legend+250,f'Generatore Unreal · seed {first_seed} · scala squadra indipendente dal numero di giocatori ammessi',19,color='#64717a')
    d.save(output/f'overview-{n}v{n}')
    for stem,title,identifiers in (
        ('central-fire','CENTRAL BUILDING / FIRE TRAINING',('CentralBuilding','FireTraining')),
        ('rooms-fire','ROOMS / FIRE TRAINING',('Rooms','FireTraining')),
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
    # Compare actual seeds side by side: area/proportions and structural counts
    # should be visible without having to switch between individual SVG tabs.
    seeds=list(dict.fromkeys(p['seed'] for p in plans))[:3]
    varied=[p for ident in ('Rooms','Village') for seed in seeds for p in plans if p['template']==ident and p['seed']==seed]
    comparisons=[]
    if varied:
        comparison=Drawing(620*len(seeds),1510)
        comparison.text(32,22,f'{n} VS {n} · VARIANTI ROOMS / VILLAGE',32,bold=True)
        comparison.text(32,69,'Seed a confronto alla stessa scala · dimensioni in metri · griglia 5 m',21,color='#64717a')
        variety_scale=min(min(440/p['dimensions_m'][0],390/p['dimensions_m'][1]) for p in varied)
        for i,plan in enumerate(varied):
            card(comparison,plan,(i%len(seeds))*620,122+(i//len(seeds))*655,620,635,variety_scale)
        comparison.text(32,1462,'Topologie del generatore reale · 1000 m² per giocatore previsto, ±10% sull’area',19,color='#64717a')
        comparison.save(output/f'rooms-village-{n}v{n}')
        comparisons.append(f'<h2>Variabilità Rooms / Village</h2><a href="rooms-village-{n}v{n}.svg"><img src="rooms-village-{n}v{n}.svg" alt="Confronto quotato delle varianti Rooms e Village"/></a>')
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
    room_variants=[p for p in plans if p['template']=='Rooms' and p['rooms']==4][:3]
    if room_variants:
        variants=Drawing(800*len(room_variants),1100)
        variants.text(32,22,f'ROOMS {n} VS {n} · VARIANTI DELLE SALE',32,bold=True)
        variants.text(32,66,'Con o senza passaggio centrale · dimensioni e aree reali · stessa scala',21,color='#64717a')
        variant_scale=min(min(620/p['dimensions_m'][0],680/p['dimensions_m'][1]) for p in room_variants)
        for i,plan in enumerate(room_variants):card(variants,plan,i*800,110,800,950,variant_scale)
        variants.save(output/f'rooms-variants-{n}v{n}')
    cards=[]
    for plan in plans:
        f=f'{plan["template"]}-seed{plan["seed"]}'
        tw,th,_=plan['dimensions_m']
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
        editor=Path(os.environ.get('UE_ROOT','/Users/Shared/Epic Games/UE_5.8'))/'Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor'
        command=[str(editor),str(ROOT/'RespawnAndRage.uproject'),'/Engine/Maps/Entry','-nullrhi','-nosound','-unattended','-NoSplash','-Multiprocess','-stdout','-FullStdOutLogOutput','-ExecCmds=Automation RunTests EclipseRecoil.Maps.TeamSizing','-TestExit=Automation Test Queue Empty',f'-ERMapPlanTeamSize={args.team_size}','-ERMapPlanSeeds='+','.join(map(str,args.seeds)),f'-ERMapPlanVerifySeeds={args.verify_seeds}']
        if templates:
            command.append('-ERMapPlanTemplates='+','.join(templates))
        before=__import__('time').time()
        with log.open('w') as f:
            result=subprocess.run(command,cwd=ROOT,stdout=f,stderr=subprocess.STDOUT,timeout=1200)
        lines=log.read_text(errors='replace')
        print('\n'.join(s for s in lines.splitlines() if 'ER_MAP_' in s or 'Result={' in s or 'LogAutomationController: Error:' in s))
        if result.returncode or 'Result={Fail}' in lines or 'Result={Success} Name={TeamSizing}' not in lines or not export.exists() or export.stat().st_mtime<before:
            raise SystemExit(f'Native generator failed; see {log}')
    if not args.reuse:
        receipt.write_text(json.dumps({'policy': 'template-area-density-v32', 'sha256': hashlib.sha256(export.read_bytes()).hexdigest()}))
    elif not receipt.exists() or json.loads(receipt.read_text()).get('policy') != 'template-area-density-v32' or json.loads(receipt.read_text()).get('sha256') != hashlib.sha256(export.read_bytes()).hexdigest():
        raise SystemExit('Native export is not verified; regenerate without --reuse')
    plans=json.loads(export.read_text())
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
