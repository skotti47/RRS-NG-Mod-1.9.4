import json,struct,pathlib,collections,sys,math,itertools,re,functools,xml.etree.ElementTree as ET
route=pathlib.Path(sys.argv[1]);out=pathlib.Path(sys.argv[2]);old=json.loads((route/'ng_turnouts.json').read_text(encoding='utf-8-sig'))
# Match measured four independent rail-blade meshes to preserved template geometry, never just filenames.
def sub(a,b):return tuple(x-y for x,y in zip(a,b))
def add(a,b):return tuple(x+y for x,y in zip(a,b))
def mul(a,k):return tuple(x*k for x in a)
def dot(a,b):return sum(x*y for x,y in zip(a,b))
def unit(a):return mul(a,1/math.sqrt(dot(a,a))) if dot(a,a)>1e-12 else (0,0,0)
def rot(v,angles):
 x,y,z=v;a,b,c=[math.radians(-i) for i in angles];y,z=y*math.cos(a)-z*math.sin(a),y*math.sin(a)+z*math.cos(a);x,z=x*math.cos(b)+z*math.sin(b),-x*math.sin(b)+z*math.cos(b);return x*math.cos(c)-y*math.sin(c),x*math.sin(c)+y*math.cos(c),z
@functools.lru_cache(None)
def pts(n):return [tuple(map(float,l.split()[:3])) for l in (route/'topology/trajectories'/(n+'.traj')).read_text().splitlines() if l.strip()]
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
cs=[]
for e in ET.parse(route/'topology/topology.xml').getroot().findall('Switch'):
 for s in ('fwd','bwd'):
  try:a,b=path(e,s,'Plus'),path(e,s,'Minus')
  except (OSError,ValueError):continue
  if a and b and len(a[1])>=2 and len(b[1])>=2 and math.dist(a[1][0],b[1][0])<.4:cs.append((e.findtext('Name'),s,a,b,unit(sub(a[1][1],a[1][0]))))
nodegrid=collections.defaultdict(list)
for c in cs:nodegrid[tuple(math.floor(x/4) for x in c[2][1][0])].append(c)
def nearby(p):
 k=tuple(math.floor(x/4) for x in p);return [c for delta in itertools.product((-1,0,1),repeat=3) for c in nodegrid[add(k,delta)]]
def geometry(p):
 d=json.loads(p.read_text());a=d['accessors'];v=d['bufferViews'];prim=d['meshes'][0]['primitives'][0];assert len(d['nodes'])==len(d['meshes'])==len(d['meshes'][0]['primitives'])==1 and d['nodes'][0]=={'mesh':0}
 bu=[(p.parent/b['uri'].replace(chr(92),'/')).read_bytes() for b in d['buffers']]
 def read(i):
  x=a[i];y=v[x['bufferView']];b=bu[y['buffer']];fmt={5126:'f',5125:'I',5123:'H',5121:'B'}[x['componentType']]*{'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4}[x['type']];s=struct.Struct('<'+fmt);return [s.unpack_from(b,y.get('byteOffset',0)+x.get('byteOffset',0)+k*y.get('byteStride',s.size)) for k in range(x['count'])]
 pos=read(prim['attributes']['POSITION']);inds=[i[0] for i in read(prim['indices'])];parent=list(range(len(pos)))
 def root(x):
  while parent[x]!=x:parent[x]=parent[parent[x]];x=parent[x]
  return x
 def union(a,b):
  a,b=root(a),root(b)
  if a!=b:parent[a]=b
 seen={}
 for i,x in enumerate(pos):
  k=tuple(round(q,4) for q in x)
  if k in seen:union(i,seen[k])
  else:seen[k]=i
 for i in range(0,len(inds),3):union(inds[i],inds[i+1]);union(inds[i],inds[i+2])
 g=collections.defaultdict(list)
 for i,x in enumerate(pos):g[root(i)].append(i)
 out=collections.defaultdict(list)
 for ix in g.values():
  if len(ix) not in [157,92,17,9,154,89]:continue
  pp=[pos[i] for i in ix];ext=[max(p[k] for p in pp)-min(p[k] for p in pp) for k in range(3)]
  if 5<math.hypot(ext[0],ext[2])<14 and ext[1]<.3:out[len(ix)].append((ix,pp))
 return out

def centroid(p):return tuple(sum(x[k] for x in p)/len(p) for k in range(3))
def axis(p,c):
 xx=sum((q[0]-c[0])**2 for q in p);zz=sum((q[2]-c[2])**2 for q in p);xz=sum((q[0]-c[0])*(q[2]-c[2]) for q in p);return .5*math.atan2(2*xz,xx-zz)
def transform(p,c,s,t):return add((c*p[0]-s*p[2],p[1],s*p[0]+c*p[2]),t)
def match(a,b):
 # Cloud shape verification for each named component, including vertex duplication counts; order is not assumed.
 at=sum(a,[]);bt=sum(b,[]);ca,cb=centroid(at),centroid(bt);ang=axis(bt,cb)-axis(at,ca)
 result=[]
 for angle in (ang,ang+math.pi):
  c,s=math.cos(angle),math.sin(angle);t=sub(cb,transform(ca,c,s,(0,0,0)));errs=[]
  for aa,bb in zip(a,b):
   for p in aa:
    q=transform(p,c,s,t);dist=min(math.dist(q,x) for x in bb);errs.append(dist)
    if dist>.035:break
   if errs[-1]>.035:break
  if len(errs)==len(at) and max(errs)<=.035:
   rms=(sum(e*e for e in errs)/len(errs))**.5
   if rms<.018:result.append((rms,max(errs),c,s,t))
 return result
refs={}
for side,d in itertools.product('LR',['Pr','Nz']):
 for lengthname,ks,tip,heel in [('1l9',[157,92,17,9],.35,8.70),('1l11',[154,89,17,9],3.66,16.20)]:
  n=f'TSM_Jction_{lengthname}_{side}_{d}'
  p=route/'models'/'tracks'/(n+'.gltf')
  if not p.exists():continue
  g=geometry(p)
  if all(len(g[k])==1 for k in ks):refs[n]=([g[k][0][1] for k in ks],ks,tip,heel,1 if d=='Pr' else -1,1 if side=='L' else -1)
print('references',list(refs),flush=True)
refpaths={}
for l in (route/'objects.ref').read_text(encoding='utf-8-sig').splitlines():
 q=l.split();
 if len(q)>1:refpaths[q[0]]=q[1].lstrip('/').replace(chr(92),'/')
maprows=collections.defaultdict(list)
for l in (route/'topology/map/route1.map').read_text(encoding='utf-8-sig').splitlines():
 q=l.strip(';').split(',');n=q[0];ref=refpaths.get(n,'')
 if len(q)!=7 or not re.search(r'models/',ref,re.I) or not re.search(r'(str_|[12]track[0-9]*[+-]|2tr2|TSM_Junction|TSM_track|TSM_Jction)',ref,re.I) or 'nasip' in n.lower():continue
 try:p=list(map(float,q[1:]));assert len(p)==6;maprows[n].append(p)
 except:continue
oldslots={(x['name'],x['direction']) for x in old['bindings']};oldplacements={(x['label'],tuple(x['position']),tuple(x['rotation'])) for x in old['bindings']};families={};bindings=[];rejected=[];existing=json.loads((out/'composite-audit.json').read_text())['families']
for label,rows in maprows.items():
 if label.startswith('TSM_Jction_') or label in existing:continue # only newly discovered labels
 p=route/refpaths[label]
 try:g=geometry(p)
 except Exception as e:rejected.append([label,'geometry error',str(e)]);continue
 if not g:continue
 parts=[]
 for prim,ks in [(157,[157,92,17,9]),(154,[154,89,17,9])]:
  if any(k not in g for k in ks):continue
  for ix,aa in g[prim]:
   cca=centroid(aa);cands=[[x for x in g[k] if math.dist(centroid(x[1]),cca)<3] for k in ks[1:]]
   if any(not c for c in cands):continue
   options=[]
   for combo in itertools.product(*cands):
    groups=[(ix,aa)]+list(combo);bb=[x[1] for x in groups]
    for ref,(rr,kk,tip,heel,direction,side) in refs.items():
     if ks!=kk:continue
     for rms,err,c,s,t in match(rr,bb):
      anchor=transform((0,.3114,-direction*tip),c,s,t);ax=transform((0,0,-direction),c,s,(0,0,0));lat=transform((1,0,0),c,s,(0,0,0));options.append(dict(ref=ref,err=err,rms=rms,c=c,s=s,t=t,anchor=anchor,axis=ax,lateral=lat,tip=tip,heel=heel,direction=direction,side=side,vertices=sum([x[0] for x in groups],[])))
   if options:parts.append(options)
 if not parts:continue
 families[label]=[]
 for i,opts in enumerate(parts):
  # Equivalent rotated templates may produce the same physical part; resolve only using topology.
  families[label].append(dict(part=i,options=opts))
  for row in rows:
   loc,angle=row[:3],row[3:];world=lambda v:add(loc,rot((v[0],-v[2],v[1]),angle));vec=lambda v:rot((v[0],-v[2],v[1]),angle)
   cand=[]
   for q in opts:
    anchor=world(q['anchor']);ax=vec(q['axis']);lat=vec(q['lateral'])
    for node in nearby(anchor):
     name,side,plus,minus,tangent=node;dist=math.dist(anchor,plus[1][0]);
     if dist>1.2 or dot(ax,tangent)<.97:continue
     d=min(15,length(plus[1]),length(minus[1]));
     if d<7:continue
     pa,pb=sample(plus[1],d-.001),sample(minus[1],d-.001);xa,xb=dot(sub(pa,anchor),lat),dot(sub(pb,anchor),lat)
     if abs(xa)>.55 or (-q['side'])*(xb-xa)<.08:continue
     cand.append((dist,q['rms'],name,side,plus[0],minus[0],q))
   cand.sort(key=lambda c:(c[0],c[1]));unique={(x[2],x[3]) for x in cand}
   if len(unique)!=1:rejected.append([label,i,row,'no unique topology',list(unique)]);continue
   dist,rms,name,side,plus,minus,q=cand[0]
   if (name,side) in oldslots:rejected.append([label,i,row,'already animated',name,side]);continue
   bindings.append(dict(label=label,part=i,position=loc,rotation=angle,name=name,direction=side,plus=plus,minus=minus,error_m=dist,template=q['ref'],rms=rms,variant=opts.index(q)))
 print(label,'parts',len(parts),'bindings',sum(x['label']==label for x in bindings),flush=True)
# Do not choose among distinct shapes competing for the same signed switch.
dup=collections.Counter((x['name'],x['direction']) for x in bindings);good=[x for x in bindings if dup[(x['name'],x['direction'])]==1]
(out/'extended-audit.json').write_text(json.dumps(dict(families=families,bindings=good,duplicates=[x for x in bindings if dup[(x['name'],x['direction'])]>1],rejected=rejected),ensure_ascii=False,indent=2),encoding='utf-8')
print('SUMMARY',len(cs),'old',len(oldslots),'new',len(good),'duplicate candidates',len(bindings)-len(good),'families',len(families),'model labels',len(maprows),flush=True)
for x in good:
 if x['name'] in ['rg_25','rg_9','rg_11','rg_7']:print('TARGET',x,flush=True)