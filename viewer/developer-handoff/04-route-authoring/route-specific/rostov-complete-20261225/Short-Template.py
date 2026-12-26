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
from PIL import Image,ImageDraw,ImageFont
j=json.loads((r/'ng_turnouts.json').read_text());target='slsk_75x2';side='bwd';e=next(x for x in ET.parse(r/'topology/topology.xml').getroot().findall('Switch') if x.findtext('Name')==target)
def traj(n):return np.array([tuple(map(float,l.split()[:3])) for l in (r/'topology/trajectories'/(n+'.traj')).read_text().splitlines() if l.strip()])[::-1]
p=traj(e.findtext('bwdPlusTraj'));b=traj(e.findtext('bwdMinusTraj'));origin=p[0];axis=unit(p[1]-p[0]);lat=unit(np.cross(axis,[0,0,1]));up=np.cross(lat,axis);basis=np.array([lat,axis,up])
label='str_salsk_new_8';row=next(x for x in json.loads((out/'legacy-rail-audit.json').read_text()) if x['name']==target)['plusModels'][0];loc=row['position'];R=mat(row['rotation'])
src=r/j['families'][label]['base'];d,pos,inds,norm,uv=geo(src);rel=(pos[:,[0,2,1]]*[1,-1,1]@R.T+loc-origin)@basis.T;g=groups(pos,inds)
selected=[];sets=[]
for gid,count in [(715073,109),(715077,76),(693448,9)]:
 assert len(g[gid])==count,(gid,len(g[gid]));ix=g[gid];selected.extend(ix);sets.append(ix)
 print(gid,count,np.round(rel[ix].min(axis=0),3),np.round(rel[ix].max(axis=0),3))
owner=np.full(len(pos),-1,dtype=int);owner[selected]=1;t=owner[inds];assert np.all(t[:,0]==t[:,1]) and np.all(t[:,0]==t[:,2])
W,H=1350,700;im=Image.new('RGB',(W,H),(24,28,32));dr=ImageDraw.Draw(im);font=ImageFont.truetype(r'C:\Windows\Fonts\segoeui.ttf',16)
for k in range(2):
 y0=k*H//2;dr.text((20,y0+4),('PLUS' if k==0 else 'MINUS')+'   Salsk 75x2  |  exact existing blades (blue)',font=font,fill='white')
 def xy(v):return (int(40+(v[1]+1)/8*(W-75)),int(y0+30+(2-v[0])/4*(H//2-65)))
 for t0 in range(-1,8):dr.line([xy((-2,t0,0)),xy((2,t0,0))],fill=(48,52,55));dr.text(xy((-1.9,t0,0)),str(t0),font=font,fill='white')
 for tri in rel[inds[t[:,0]<0]]:
  if tri[:,1].max()<-1 or tri[:,1].min()>7 or tri[:,0].max()<-2 or tri[:,0].min()>2 or tri[:,2].min()<-.10 or tri[:,2].max()>.10:continue
  dr.polygon([xy(v) for v in tri],fill=(145,150,155))
 for tri in rel[inds[t[:,0]==1]]:
  if tri[:,2].min()<-.10 or tri[:,2].max()>.10:continue
  tri=tri.copy()
  if k:
   u=np.clip((4.36-tri[:,1])/4.36,0,1);tri[:,0]-=.145*u*u*(3-2*u)
  dr.polygon([xy(v) for v in tri],fill=(86,206,244))
im.save(out/'short-blade-reference.png')
# Coordinates in canonical glTF: x lateral, Y vertical, -Z longitudinal.
shapes=[rel[ix][:,[0,2,1]]*[1,1,-1] for ix in sets]
(out/'short-reference.json').write_text(json.dumps({'shapes':[x.tolist() for x in shapes],'anchor':[0,0,0],'tip':0.,'heel':4.36,'direction':1,'side':-1},indent=2),encoding='utf8')