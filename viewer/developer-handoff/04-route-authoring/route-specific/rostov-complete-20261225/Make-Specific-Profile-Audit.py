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
j=json.loads((r/'ng_turnouts.json').read_text());legacy=json.loads((out/'legacy-rail-audit.json').read_text());nodes={x.findtext('Name'):x for x in ET.parse(r/'topology/topology.xml').getroot().findall('Switch')}
def getpath(e,s,b):
 n=e.findtext(s+b+'Traj');rev=e.findtext(s+b+'TrajReversed');n=n or rev
 p=np.array([tuple(map(float,l.split()[:3])) for l in (r/'topology/trajectories'/(n+'.traj')).read_text().splitlines() if l.strip()])
 return p[::-1] if (s=='bwd')!=bool(rev) else p
results=[]
for name,s,selected in [('slsk_91','bwd',[(347600,58,1),(113141,67,1),(113030,18,1),(113203,42,-1),(347612,34,-1),(113225,10,-1)]),('tim_47','bwd',[(399774,146,1),(399778,79,-1),(295333,17,1),(295563,9,-1)]),('rg_62','fwd',[(10494,157,1),(10568,92,-1),(10352,17,1),(10612,9,-1)])]:
 e=nodes[name];p=getpath(e,s,'Plus');q=getpath(e,s,'Minus');origin=p[0];axis=unit(p[1]-p[0]);lat=unit(np.cross(axis,[0,0,1]));up=np.cross(lat,axis);basis=np.array([lat,axis,up]);P=(p-origin)@basis.T;M=(q-origin)@basis.T;length=min(15,P[-1,1],M[-1,1]);delta=np.interp(length-.001,M[:,1],M[:,0])-np.interp(length-.001,P[:,1],P[:,0]);assert delta<-.35
 entry=next(x for x in legacy if x['name']==name and x['direction']==s);m=entry['plusModels'][0];label=m['label'];loc=np.array(m['position']);R=mat(m['rotation']);src=r/(j['families'][label]['base'] if label in j['families'] else m['model']);d,pos,inds,norm,uv=geo(src);g=groups(pos,inds);rel=(pos[:,[0,2,1]]*[1,-1,1]@R.T+loc-origin)@basis.T
 vertices=[];heels=[];tips=[]
 for gid,count,sign in selected:
  ix=g[gid];assert len(ix)==count;z=rel[ix];mn=z.min(axis=0);mx=z.max(axis=0);x=z[:,0]-np.interp(z[:,1],P[:,1],P[:,0]);assert -.9<mn[1]<2 and 7.3<mx[1]<9.5 and np.all(x*sign>.40) and np.all(x*sign<1.10) and mn[2]>-.28 and -.04<mx[2]<.08
  vertices.extend(ix);heels.append(mx[1]);tips.append(mn[1]);print(name,gid,count,'range',np.round(mn,3),np.round(mx,3),flush=True)
 assert max(heels)-min(heels)<.16 and len(vertices)==len(set(vertices))
 owner=np.full(len(pos),False);owner[vertices]=True;t=owner[inds];assert np.all(t[:,0]==t[:,1]) and np.all(t[:,0]==t[:,2])
 def local_dir(v):return (np.array(v)@R)[[0,2,1]]*[1,1,-1]
 R3=np.array([local_dir(lat),local_dir(up),local_dir(-axis)]);shift=local_dir(origin-loc)
 b=dict(name=name,direction=s,plus=entry['plus'],minus=entry['minus'],label=label,position=m['position'],rotation=m['rotation'],src=str(src.relative_to(r)).replace(chr(92),'/'),invert=False,template='Measured separated author rail surfaces',matrix=R3.tolist(),t=shift.tolist(),tip=float(max(0,min(tips))),heel=float(max(heels)),side=1,vertices=sorted(map(int,vertices)))
 results.append([b])
(out/'specific-profile-matches.json').write_text(json.dumps(results,indent=2),encoding='utf8')
print('VERIFIED',len(results))