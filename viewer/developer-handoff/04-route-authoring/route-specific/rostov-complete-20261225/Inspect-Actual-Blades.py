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
target=sys.argv[3];side=sys.argv[4]
def traj(e,s,k):
 n=e.findtext(s+k+'Traj');rev=e.findtext(s+k+'TrajReversed');n=n or rev
 p=np.array([tuple(map(float,l.split()[:3])) for l in (r/'topology/trajectories'/(n+'.traj')).read_text().splitlines() if l.strip()])
 return p[::-1] if (s=='bwd')!=bool(rev) else p
e=next(x for x in ET.parse(r/'topology/topology.xml').getroot().findall('Switch') if x.findtext('Name')==target)
p=traj(e,side,'Plus');q=traj(e,side,'Minus');origin=p[0];axis=unit(p[1]-p[0]);lat=unit(np.cross(axis,[0,0,1]));up=np.cross(lat,axis);basis=np.array([lat,axis,up])
j=json.loads((r/'ng_turnouts.json').read_text());audit=json.loads((out/'legacy-rail-audit.json').read_text());entry=next(x for x in audit if x['name']==target and x['direction']==side)
models={ (c['label'],tuple(c['position']),tuple(c['rotation'])):c for c in entry['plusModels'][:1]+entry['minusModels'][:1] }
for _,c in models.items():
 label=c['label'];loc=c['position'];angles=c['rotation'];src=r/(j['families'][label]['base'] if label in j['families'] else c['model']);print('MODEL',label,src)
 d,pos,inds,norm,uv=geo(src);rot=mat(angles);rel=(pos[:,[0,2,1]]*[1,-1,1]@rot.T+loc-origin)@basis.T
 for gid,ix in groups(pos,inds).items():
  z=rel[ix];mn=z.min(axis=0);mx=z.max(axis=0)
  if mn[1]>11 or mx[1]<-.1 or mx[1]-mn[1]<2 or mn[0]>2 or mx[0]<-2 or mx[2]<-.1 or mn[2]<-.30:continue
  if len(ix)<8:continue
  select=z[(z[:,1]>=-1)&(z[:,1]<=11)]
  print(gid,'vertices',len(ix),'bounds',np.round(mn,3),np.round(mx,3),'near',np.round(select.min(axis=0),3) if len(select) else '',np.round(select.max(axis=0),3) if len(select) else '')