import pathlib,sys,json,numpy as np,math,collections,struct,xml.etree.ElementTree as ET
r=pathlib.Path(sys.argv[1]);out=pathlib.Path(sys.argv[2])
def mat(angles):
 a,b,c=np.radians(-np.array(angles));Rx=np.array([[1,0,0],[0,np.cos(a),-np.sin(a)],[0,np.sin(a),np.cos(a)]]);Ry=np.array([[np.cos(b),0,np.sin(b)],[0,1,0],[-np.sin(b),0,np.cos(b)]]);Rz=np.array([[np.cos(c),-np.sin(c),0],[np.sin(c),np.cos(c),0],[0,0,1]])
 return Rz@Ry@Rx
def unit(a):return a/np.linalg.norm(a)
def geo(p):
 d=json.loads(p.read_text());a=d['accessors'];v=d['bufferViews'];prim=d['meshes'][0]['primitives'][0];bu=[(p.parent/b['uri'].replace(chr(92),'/')).read_bytes() for b in d['buffers']]
 def read(i):
  x=a[i];y=v[x['bufferView']];b=bu[y['buffer']];dt={5126:'<f4',5125:'<u4',5123:'<u2',5121:'u1'}[x['componentType']];n={'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4}[x['type']];sz=np.dtype(dt).itemsize;return np.ndarray((x['count'],n),dtype=dt,buffer=b,offset=y.get('byteOffset',0)+x.get('byteOffset',0),strides=(y.get('byteStride',n*sz),sz)).copy()
 pos=read(prim['attributes']['POSITION']);inds=read(prim['indices']).reshape(-1,3)
 return d,pos,inds,read(prim['attributes']['NORMAL']),read(prim['attributes']['TEXCOORD_0'])
def groups(pos,inds):
 parent=list(range(len(pos)))
 def root(x):
  while parent[x]!=x:parent[x]=parent[parent[x]];x=parent[x]
  return x
 def union(a,b):
  a,b=root(int(a)),root(int(b))
  if a!=b:parent[a]=b
 seen={}
 for i,x in enumerate(pos):
  k=tuple(round(float(q),4) for q in x)
  if k in seen:union(i,seen[k])
  else:seen[k]=i
 for a,b,c in inds:union(a,b);union(a,c)
 g=collections.defaultdict(list)
 used=set(inds.flatten().tolist())
 for i in used:g[root(i)].append(i)
 return g
import itertools,functools,copy
from scipy.spatial import cKDTree
j=json.loads((r/'ng_turnouts.json').read_text());legacy=json.loads((out/'legacy-rail-audit.json').read_text());old={(b['name'],b['direction']) for b in j['bindings']}
# The traditional templates contain four components: two rails and their tops.
# Model export may weld either top to its rail; verify the union of vertices, never count alone.
counts={157,92,17,9,154,89,174,101,171,98}
@functools.lru_cache(maxsize=24)
def components(src):
 d,pos,inds,norm,uv=geo(src);gg=groups(pos,inds);g=collections.defaultdict(list)
 for gid,ix in gg.items():
  if len(ix) not in counts:continue
  pp=pos[ix];mn=pp.min(axis=0);mx=pp.max(axis=0);ext=mx-mn
  if 5<math.hypot(ext[0],ext[2])<14 and ext[1]<.3:g[len(ix)].append((np.array(ix),pp.astype(float)))
 return g
refs=[]
for lengthname,c0,c1,tip,heel in [('1l9',157,92,.35,8.70),('1d9',157,92,.35,8.70),('1r9',157,92,.35,8.70),('1l11',154,89,3.66,16.20)]:
 for side,direct in itertools.product('LR',['Pr','Nz']):
  name=f'TSM_Jction_{lengthname}_{side}_{direct}';p=r/'models/tracks'/(name+'.gltf')
  if not p.exists():continue
  g=components(p)
  if not all(len(g[k])==1 for k in (c0,c1,17,9)):continue
  A,B,C,D=[g[k][0][1] for k in (c0,c1,17,9)]
  for variant in [(A,B,C,D),(A,np.concatenate([B,D]),C),(np.concatenate([A,C]),B,D),(np.concatenate([A,C]),np.concatenate([B,D]))]:
   refs.append(dict(name=name,shapes=variant,sizes=tuple(len(x) for x in variant),tip=tip,heel=heel,direction=1 if direct=='Pr' else -1,side=1 if side=='L' else -1))
print('reference variants',len(refs),flush=True)
def centroid(p):return p.mean(axis=0)
def axis(p,c):
 x=p[:,0]-c[0];z=p[:,2]-c[2];return .5*math.atan2(2*np.dot(x,z),np.dot(x,x)-np.dot(z,z))
def trans(p,c,s,t):return p@np.array([[c,0,s],[0,1,0],[-s,0,c]])+t
def match(rr,bb):
 a=np.concatenate(rr);b=np.concatenate(bb);ca=centroid(a);cb=centroid(b);ang=axis(b,cb)-axis(a,ca);result=[]
 for angle in (ang,ang+math.pi):
  c,s=math.cos(angle),math.sin(angle);R=np.array([[c,0,s],[0,1,0],[-s,0,c]]);t=cb-ca@R
  trees=[cKDTree(ba) for ba in bb]
  for _ in range(10):
   mapped=[];worst=0
   for aa,ba,tree in zip(rr,bb,trees):
    dist,idx=tree.query(aa@R+t);worst=max(worst,float(dist.max()));mapped.append(ba[idx])
   if worst>.22:break
   dest=np.concatenate(mapped);cA=a.mean(axis=0);cB=dest.mean(axis=0);U,_,Vt=np.linalg.svd((a-cA).T@(dest-cB));R=U@Vt
   if np.linalg.det(R)<0:U[:,-1]*=-1;R=U@Vt
   t=cB-cA@R
  else:
   err=[]
   for aa,ba,tree in zip(rr,bb,trees):
    tr=aa@R+t;dist=tree.query(tr)[0];inv=cKDTree(tr).query(ba)[0]
    if max(dist.max(),inv.max())>.035:break
    err.extend(dist)
   if len(err)==len(a):
    rms=float(np.sqrt(np.mean(np.square(err))))
    if rms<.018:result.append((rms,float(max(err)),R,t))
 return result
@functools.lru_cache(maxsize=32)
def model_parts(src):
 g=components(src);parts={}
 for ref in refs:
  sizes=ref['sizes'];k=sizes[0]
  if k not in g or any(x not in g for x in sizes[1:]):continue
  for ix,A in g[k]:
   ca=centroid(A);choices=[[x for x in g[m] if np.linalg.norm(centroid(x[1])-ca)<3] for m in sizes[1:]]
   if any(not x for x in choices):continue
   for combo in itertools.product(*choices):
    gg=[(ix,A)]+list(combo);allix=np.concatenate([x[0] for x in gg])
    if len(set(allix))!=len(allix):continue
    for rms,err,R,t in match(ref['shapes'],[x[1] for x in gg]):
     tip,heel,direction,side=[ref[k] for k in ('tip','heel','direction','side')]
     anchor=np.array([0,.3114,-direction*tip])@R+t;ax=np.array([0,0,-direction])@R;lat=np.array([1,0,0])@R
     key=tuple(sorted(map(int,allix)));p=dict(template=ref['name'],rms=rms,error=err,matrix=R.tolist(),t=t.tolist(),anchor=anchor.tolist(),axis=ax.tolist(),lat=lat.tolist(),tip=tip,heel=heel,templateDirection=direction,side=side,vertices=list(key))
     parts.setdefault(key,[]).append(p)
 return list(parts.values())
@functools.lru_cache(None)
def pts(n):return np.array([tuple(map(float,l.split()[:3])) for l in (r/'topology/trajectories'/(n+'.traj')).read_text().splitlines() if l.strip()])
def path(e,s,b):
 n=e.findtext(s+b+'Traj');rev=e.findtext(s+b+'TrajReversed');n=n or rev
 if not n:return None
 p=pts(n)
 if (s=='bwd')!=bool(rev):p=p[::-1]
 return n,p
def length(pp):return np.linalg.norm(np.diff(pp,axis=0),axis=1).sum()
def sample(pp,d):
 cum=np.r_[0,np.cumsum(np.linalg.norm(np.diff(pp,axis=0),axis=1))]
 return np.array([np.interp(d,cum,pp[:,i]) for i in range(3)])
nodes={x.findtext('Name'):x for x in ET.parse(r/'topology/topology.xml').getroot().findall('Switch')}
results=[]
for entry in legacy:
 name,s=entry['name'],entry['direction']
 if (name,s) in old or not entry.get('plusModels') or not entry.get('minusModels'):continue
 a,b=path(nodes[name],s,'Plus'),path(nodes[name],s,'Minus');pa,pb=a[1],b[1];pt=pa[0];tang=unit(pa[1]-pt)
 d=min(15,length(pa),length(pb))-.001
 if d<14.9 or np.linalg.norm(pt-pb[0])>.03:continue
 P,M=sample(pa,d),sample(pb,d);models={(c['label'],tuple(c['position']),tuple(c['rotation'])):c for c in entry['plusModels']+entry['minusModels']}
 found=[]
 for k,m in models.items():
  label,loc,angles=k;loc=np.array(loc);R=mat(angles)
  existing=[x for x in j['bindings'] if x['label']==label and x['position']==list(k[1]) and x['rotation']==list(k[2])]
  src=r/(j['families'][label]['base'] if existing else m['model'])
  try:parts=model_parts(src)
  except Exception as e:print('ERROR',label,str(e),flush=True);continue
  def vec(v):return (np.array(v)[[0,2,1]]*[1,-1,1])@R.T
  for opts in parts:
   for q in opts:
    anchor=loc+vec(q['anchor']);ax=vec(q['axis']);lat=vec(q['lat']);sep=pt-anchor;dv=np.linalg.norm(sep);dx=np.dot(sep,lat);dt=np.dot(sep,ax)
    if dv>4 or abs(dx)>.06 or abs(dt)>3.8:continue
    dp=np.dot(unit(pa[1]-pt),ax);dm=np.dot(unit(pb[1]-pb[0]),ax)
    st=np.dot(P-pt,lat);br=np.dot(M-pt,lat)
    normal=dp>=.9995 and abs(st)<=.12 and -q['side']*(br-st)>.15
    reverse=dm>=.9995 and abs(br)<=.12 and -q['side']*(st-br)>.15
    if not (normal or reverse):continue
    found.append(dict(name=name,direction=s,plus=a[0],minus=b[0],label=label,position=list(k[1]),rotation=list(k[2]),src=str(src.relative_to(r)).replace(chr(92),'/'),invert=bool(reverse and not normal),dist=float(dv),latErr=float(dx),alongErr=float(dt),**q))
 # Multiple rotated reference templates can be equivalent; verify actual motion in next stage.
 keyed=collections.defaultdict(list)
 for x in found:keyed[(x['label'],tuple(x['position']),tuple(x['rotation']),tuple(x['vertices']),x['invert'])].append(x)
 if len(keyed)==1:
  vals=next(iter(keyed.values()));results.append(vals);x=vals[0];print('MATCH',name,s,x['label'],'v',len(x['vertices']),'invert',x['invert'],'distance',round(x['dist'],3),'options',len(vals),flush=True)
 elif found:print('AMBIGUOUS',name,s,len(keyed),flush=True)
 (out/'merged-3d-matches.json').write_text(json.dumps(results,indent=2),encoding='utf8')
print('TOTAL',len(results),flush=True)