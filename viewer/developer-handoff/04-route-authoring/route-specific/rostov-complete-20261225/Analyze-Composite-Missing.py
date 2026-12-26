import json,pathlib,collections,xml.etree.ElementTree as ET,math,re,functools,sys
r=pathlib.Path(sys.argv[1]);out=pathlib.Path(sys.argv[2]);j=json.loads((r/'ng_turnouts.json').read_text(encoding='utf-8-sig'));old={(b['name'],b['direction']) for b in j['bindings']}
ref={l.split()[0]:l.split()[1] for l in (r/'objects.ref').read_text(encoding='utf-8-sig').splitlines() if len(l.split())>=2}
def sub(a,b):return tuple(x-y for x,y in zip(a,b))
def add(a,b):return tuple(x+y for x,y in zip(a,b))
def mul(a,k):return tuple(x*k for x in a)
def dot(a,b):return sum(x*y for x,y in zip(a,b))
def unit(a):return mul(a,1/math.sqrt(dot(a,a))) if dot(a,a)>1e-12 else (0,0,0)
def rot(v,angles):
 x,y,z=v;a,b,c=[math.radians(-i) for i in angles];y,z=y*math.cos(a)-z*math.sin(a),y*math.sin(a)+z*math.cos(a);x,z=x*math.cos(b)+z*math.sin(b),-x*math.sin(b)+z*math.cos(b);return x*math.cos(c)-y*math.sin(c),x*math.sin(c)+y*math.cos(c),z
@functools.lru_cache(None)
def pts(n):return [tuple(map(float,l.split()[:3])) for l in (r/'topology/trajectories'/(n+'.traj')).read_text().splitlines() if l.strip()]
def path(e,s,b):
 n=e.findtext(s+b+'Traj');rev=e.findtext(s+b+'TrajReversed');n=n or rev
 if not n:return None
 p=pts(n)
 if (s=='bwd')!=bool(rev):p=p[::-1]
 return n,p
def length(p):return sum(math.dist(x,y) for x,y in zip(p,p[1:]))
def sample(p,d):
 for x,y in zip(p,p[1:]):
  l=math.dist(x,y)
  if l>=d and l>0:return add(x,mul(sub(y,x),d/l))
  d-=l
 return p[-1]
audit=json.loads((out/'composite-audit.json').read_text()); ext=json.loads((out/'extended-audit.json').read_text());audit['families'].update(ext['families'])
rows=[];oldparts={(x['label'],tuple(x['position']),tuple(x['rotation']),x.get('part',0)) for x in j['bindings']}
for l in (r/'topology/map/route1.map').read_text(encoding='utf-8-sig').splitlines():
 q=l.strip(';').split(',')
 if len(q)!=7:continue
 label=q[0]
 if label not in audit['families']:continue
 try:pos=tuple(map(float,q[1:4]));angles=tuple(map(float,q[4:]))
 except:continue
 world=lambda v:add(pos,rot((v[0],-v[2],v[1]),angles));vec=lambda v:rot((v[0],-v[2],v[1]),angles)
 for part in audit['families'][label]:
  i=part['part']
  for k,o in enumerate(part['options']):
   anchor=world(o['anchor']);axis=vec(o['axis']);lat=vec(o['lateral']);side=o['side'];tip=o['tip'];heel=o['heel']
   rows.append(dict(label=label,part=i,variant=k,template=o['ref'],position=pos,rotation=angles,anchor=anchor,axis=axis,lat=lat,side=side,tip=tip,heel=heel,used=(label,pos,angles,i) in oldparts))
cs=[]
for e in ET.parse(r/'topology/topology.xml').getroot().findall('Switch'):
 for s in ('fwd','bwd'):
  try:a,b=path(e,s,'Plus'),path(e,s,'Minus')
  except (OSError,ValueError):continue
  if not(a and b and len(a[1])>=2 and len(b[1])>=2):continue
  if (e.findtext('Name'),s) in old:continue
  name=e.findtext('Name');pt=a[1][0];tang=unit(sub(a[1][1],pt));delta=math.dist(pt,b[1][0]);d=min(15,length(a[1]),length(b[1]));pa,pb=sample(a[1],d-.001),sample(b[1],d-.001)
  for row in rows:
   dist=math.dist(pt,row['anchor'])
   if dist>5 or dot(tang,row['axis'])<.92:continue
   lat=row['lat'];dx=dot(sub(pt,row['anchor']),lat);dz=dot(sub(pt,row['anchor']),row['axis']);st=dot(sub(pa,pt),lat);branch=dot(sub(pb,pt),lat)
   c=dict(name=name,direction=s,plus=a[0],minus=b[0],dist=round(dist,3),startDelta=round(delta,3),latErr=round(dx,3),alongErr=round(dz,3),axisDot=round(dot(tang,row['axis']),5),straight=round(st,3),branch=round(branch,3),length=round(d,3),branchSign=round(-row['side']*(branch-st),3),**row)
   cs.append(c)
print('candidates',len(cs))
for c in sorted(cs,key=lambda x:(x['name'],x['direction'],x['dist'])):print(c['name'],c['direction'],c['label'],c['part'],'dist',c['dist'],'lat',c['latErr'],'along',c['alongErr'],'dot',c['axisDot'],'straight',c['straight'],'branch',c['branch'],'sign',c['branchSign'],'length',c['length'],'delta',c['startDelta'],'used',c['used'])
(out/'composite-candidates.json').write_text(json.dumps(cs,indent=2),encoding='utf8')