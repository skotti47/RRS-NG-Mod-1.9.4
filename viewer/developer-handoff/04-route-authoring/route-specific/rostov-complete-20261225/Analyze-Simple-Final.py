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
rows=[]
oldplacements={(x['label'],tuple(x['position']),tuple(x['rotation']),x.get('part',0)) for x in j['bindings']}
for l in (r/'topology/map/route1.map').read_text(encoding='utf-8-sig').splitlines():
 q=l.strip(';').split(',')
 if len(q)!=7:continue
 label=q[0];m=re.fullmatch(r'TSM_Jction_1(d9|l9|r9|l11)_([LR])_(Pr|Nz)_?',label)
 if not m:continue
 try:pos=tuple(map(float,q[1:4]));angles=tuple(map(float,q[4:]))
 except:continue
 sign=1 if m[3]=='Pr' else -1;side=1 if m[2]=='L' else -1;tip=3.66 if m[1]=='l11' else .35;heel=16.2 if m[1]=='l11' else 8.7
 anchor=add(pos,rot((0,sign*tip,.3114),angles));axis=rot((0,sign,0),angles);lat=rot((1,0,0),angles)
 rows.append(dict(label=label,position=pos,rotation=angles,anchor=anchor,axis=axis,lat=lat,side=side,tip=tip,heel=heel,used=(label,pos,angles,0) in oldplacements))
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
   if dist>12 or dot(tang,row['axis'])<.92:continue
   lat=row['lat'];dx=dot(sub(pt,row['anchor']),lat);dz=dot(sub(pt,row['anchor']),row['axis']);st=dot(sub(pa,pt),lat);branch=dot(sub(pb,pt),lat)
   c=dict(name=name,direction=s,plus=a[0],minus=b[0],dist=round(dist,3),startDelta=round(delta,3),latErr=round(dx,3),alongErr=round(dz,3),axisDot=round(dot(tang,row['axis']),5),straight=round(st,3),branch=round(branch,3),length=round(d,3),branchSign=round(-row['side']*(branch-st),3),**row)
   cs.append(c)
print('candidates',len(cs))
for c in sorted(cs,key=lambda x:(x['name'],x['direction'],x['dist'])):print(c['name'],c['direction'],c['label'],'dist',c['dist'],'lat',c['latErr'],'along',c['alongErr'],'dot',c['axisDot'],'straight',c['straight'],'branch',c['branch'],'sign',c['branchSign'],'length',c['length'],'delta',c['startDelta'],'used',c['used'])
(out/'simple-final-candidates.json').write_text(json.dumps(cs,indent=2),encoding='utf8')