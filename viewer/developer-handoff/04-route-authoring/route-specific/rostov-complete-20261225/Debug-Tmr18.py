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
import functools,itertools
j=json.loads((r/'ng_turnouts.json').read_text());legacy=json.loads((out/'legacy-rail-audit.json').read_text());old={(b['name'],b['direction']) for b in j['bindings']}
@functools.lru_cache(maxsize=12)
def railgroups(src):
 d,pos,inds,norm,uv=geo(src);gg=groups(pos,inds);return [(gid,np.array(ix),pos[ix].astype(float)) for gid,ix in gg.items() if len(ix) in (157,92,17,9,174,101)]
@functools.lru_cache(None)
def pts(n):return np.array([tuple(map(float,l.split()[:3])) for l in (r/'topology/trajectories'/(n+'.traj')).read_text().splitlines() if l.strip()])
def path(e,s,b):
 n=e.findtext(s+b+'Traj');rev=e.findtext(s+b+'TrajReversed');n=n or rev
 if not n:return None
 p=pts(n)
 if (s=='bwd')!=bool(rev):p=p[::-1]
 return n,p
nodes={x.findtext('Name'):x for x in ET.parse(r/'topology/topology.xml').getroot().findall('Switch')}
results=[]
for entry in legacy:
 name,s=entry['name'],entry['direction']
 if name!='tmr_18':continue
 if (name,s) in old or not entry.get('plusModels') or not entry.get('minusModels'):continue
 a,b=path(nodes[name],s,'Plus'),path(nodes[name],s,'Minus');pa,pb=a[1],b[1]
 models={(c['label'],tuple(c['position']),tuple(c['rotation'])):c for c in entry['plusModels']+entry['minusModels']}
 found=[]
 for invert in (False,True):
  straight,branch=(pb,pa) if invert else (pa,pb)
  origin=straight[0];axis=unit(straight[1]-origin);lat=unit(np.cross(axis,[0,0,1]));up=np.cross(lat,axis);basis=np.array([lat,axis,up]);P=(straight-origin)@basis.T;M=(branch-origin)@basis.T;length=min(P[-1,1],M[-1,1],15)
  if length<14.9:continue
  # Only a genuinely straight alignment with a diverging branch.
  if abs(np.interp(length-.001,P[:,1],P[:,0]))>.12:continue
  delta=np.interp(length-.001,M[:,1],M[:,0])-np.interp(length-.001,P[:,1],P[:,0]);direction=1 if delta>0 else -1
  if abs(delta)<.25:continue
  for k,m in models.items():
   label,loc,angles=k;loc=np.array(loc);R=mat(angles);existing=[x for x in j['bindings'] if x['label']==label and x['position']==list(k[1]) and x['rotation']==list(k[2])]
   if not existing and label in j['families']:continue
   src=r/(j['families'][label]['base'] if existing else m['model'])
   try:gg=railgroups(src)
   except:continue
   by=collections.defaultdict(list)
   for gid,ix,pos in gg:
    rel=(pos[:,[0,2,1]]*[1,-1,1]@R.T+loc-origin)@basis.T;mn=rel.min(axis=0);mx=rel.max(axis=0)
    if name=='tmr_18' and mn[1]<2 and mx[1]>7 and mn[0]>-1.6 and mx[0]<1.6:print('DEBUG',invert,len(ix),gid,mn,mx, 'dx',np.ptp(rel[:,0]-np.interp(rel[:,1],P[:,1],P[:,0])))
    if not(-.8<=mn[1]<=2.0 and 7.3<=mx[1]<=9.5 and 7.0<=mx[1]-mn[1]<=9.3):continue
    if not(-.26<=mn[2] and -.065<=mx[2]<=.07):continue
    x=rel[:,0]-np.interp(rel[:,1],P[:,1],P[:,0]);sign=-direction if len(ix) in (157,17,174) else direction
    if not np.all((x*sign>.40)&(x*sign<1.02)):continue
    if len(ix) not in (9,17) and not(-.26<mn[2]<-.09):continue
    if len(ix) in (9,17) and not(-.065<mn[2]<.06):continue
    if len(ix) not in (9,17) and not .10<np.ptp(x)<.40:continue
    if len(ix) in (9,17) and not .015<np.ptp(x)<.25:continue
    by[len(ix)].append((gid,ix,rel))
   print('BY',invert,[(k,len(v)) for k,v in by.items()]);
   for counts in [(157,92,17,9),(157,101,17),(174,92,9),(174,101)]:
    if not all(len(by[z])==1 for z in counts):continue
    gs=[by[z][0] for z in counts];heels=[x[2][:,1].max() for x in gs]
    if max(heels)-min(heels)>.12:continue
    if len(counts)==4:
     A,B,C,D=gs
     if any(top[2][:,0].min()<rail[2][:,0].min()-.04 or top[2][:,0].max()>rail[2][:,0].max()+.04 or top[2][:,1].min()<rail[2][:,1].min()-.05 or top[2][:,1].max()>rail[2][:,1].max()+.05 for rail,top in ((A,C),(B,D))):continue
    vertices=sorted(map(int,np.concatenate([x[1] for x in gs])));heel=max(heels);assert len(vertices)==275
    def local_dir(v):return (np.array(v)@R)[[0,2,1]]*[1,1,-1]
    mat3=np.array([local_dir(lat),local_dir(up),local_dir(-axis)]);shift=local_dir(origin-loc)
    tip=min(x[2][:,1].min() for x in gs if len(x[1]) in (157,174,92,101))
    found.append(dict(name=name,direction=s,plus=a[0],minus=b[0],label=label,position=list(k[1]),rotation=list(k[2]),src=str(src.relative_to(r)).replace(chr(92),'/'),invert=invert,template='Measured long blade profile',matrix=mat3.tolist(),t=shift.tolist(),tip=float(max(0,tip)),heel=float(heel),side=-direction,vertices=vertices,groups=[int(x[0]) for x in gs]))
 if len(found)==1:
  results.append(found);x=found[0];print('MATCH',name,s,x['label'],'heel',round(x['heel'],3),'groups',x['groups'],'reversed',x['invert'],flush=True)
 elif found:print('AMBIGUOUS',name,s,len(found),flush=True)
 (out/'debug-profile-tmr18.json').write_text(json.dumps(results,indent=2),encoding='utf8')
print('TOTAL',len(results))