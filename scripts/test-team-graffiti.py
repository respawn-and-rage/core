#!/usr/bin/env python3
"""Real Metal wall/case gallery on each active map; preserves named captures."""
from pathlib import Path
import argparse,subprocess,os,re,shutil,json
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--map',choices=['Depot','CentralBuilding','MiddleEasternAlleys'],default='CentralBuilding');p.add_argument('--central-branding',action='store_true');p.add_argument('--seed',type=int);args=p.parse_args()
root=Path(__file__).resolve().parents[1];out=root/'Saved/Testing';out.mkdir(exist_ok=True,parents=True)
exe=Path(os.environ.get('UE_ROOT','/Users/Shared/Epic Games/UE_5.8'))/'Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor'
prefix='graffiti-'+args.map+('-central' if args.central_branding else '')
log=out/(prefix+'.log')
level='/Game/EclipseRecoil/Maps/L_'+args.map
if args.seed is not None: level+=f'?MapSeed={args.seed}'
extra=['-ERCentralBrandingGallery'] if args.central_branding else []
wall='GraffitiCentral' if args.central_branding else 'GraffitiWall'
(out/(wall+'.png')).unlink(missing_ok=True)
with log.open('w') as f:
    result=subprocess.run([str(exe),str(root/'RespawnAndRage.uproject'),level,'-game','-ERGraffitiGallery',*extra,'-unattended','-nosound','-NoSplash','-Multiprocess','-stdout','-FullStdOutLogOutput','-windowed','-ResX=1280','-ResY=720','-ExecCmds=t.MaxFPS 60,sg.GlobalIlluminationQuality 0,sg.ReflectionQuality 0,sg.ShadowQuality 1'],stdout=f,stderr=subprocess.STDOUT,timeout=150)
text=log.read_text(errors='replace');passed=result.returncode==0 and 'ER_GRAFFITI_GALLERY_PASS' in text
counts=re.findall(r'ER_BASE_GRAFFITI team=(\d) count=(\d+)',text)
passed &= len(counts)==2 and all(0<int(n)<=36 for t,n in counts)
branding=re.findall(r'ER_CENTRAL_BRANDING logo=(\d+) icons=(\d+)',text)
if args.central_branding: passed &= branding==[('1','2')]
poses=re.findall(r'ER_GRAFFITI_CASE_CAPTURE step=(\d) roll=([\d.-]+)',text)
passed &= len(poses)==4 and abs(float(poses[0][1]))<1 and abs(float(poses[1][1]))>45 and abs(float(poses[3][1]))<1
captures=[]
for name in ['GraffitiCase0','GraffitiCase1','GraffitiCase2','GraffitiCase3',wall]:
    src=out/(name+'.png');dest=out/(prefix+'-'+name+'.png')
    if src.exists():shutil.copy2(src,dest);captures.append(str(dest))
    else:passed=False
report={'result':'PASS' if passed else 'FAIL','map':args.map,'counts':counts,'poses':poses,'branding':branding,'captures':captures,'log':str(log)}
(out/(prefix+'-report.json')).write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
raise SystemExit(0 if passed else 1)
