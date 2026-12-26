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
for name,s,plusids in [('rg_27/2','fwd',[1128,2131]),('rg_33/2','bwd',[9073,8070]),('rg_53/2','bwd',[5061,4058]),('rg_55/2','bwd',[5023,4020])]:
 e=nodes[name];p=getpath(e,s,'Plus');q=getpath(e,s,'Minus');origin=p[0];axis=unit(p[1]-p[0]);lat=unit(np.cross(axis,[0,0,1]));up=np.cross(lat,axis);basis=np.array([lat,axis,up]);P=(p-origin)@basis.T;M=(q-origin)@basis.T
 entry=next(x for x in legacy if x['name']==name and x['direction']==s);assert entry['branchSide']==-1
 fr=[]
 for k,m,ids,stockids in [(0,entry['plusModels'][0],plusids,[]),(1,entry['minusModels'][0],[10871],[10858])]:
  label=m['label'];loc=np.array(m['position']);R=mat(m['rotation']);src=r/j['families'][label]['base'];d,pos,inds,norm,uv=geo(src);g=groups(pos,inds);rel=(pos[:,[0,2,1]]*[1,-1,1]@R.T+loc-origin)@basis.T;tr=P if k==0 else M;sign=-1 if k==0 else 1
  ix=sorted(map(int,np.concatenate([np.array(g[i]) for i in ids])));selected=rel[ix];near=selected[(selected[:,1]>.2)&(selected[:,1]<9.0)];xs=near[:,0]-np.interp(near[:,1],tr[:,1],tr[:,0]);assert np.max(abs(xs-sign*.805))<.24,(name,label,np.max(abs(xs-sign*.805)))
  assert np.min(selected[:,1])<.35 and np.max(selected[:,1])>8.7 and .65<np.median(xs)*sign<.94
  for gid in stockids:
   zz=rel[g[gid]];near=zz[(zz[:,1]>.2)&(zz[:,1]<9.)];xx=near[:,0]-np.interp(near[:,1],tr[:,1],tr[:,0]);assert np.max(abs(xx+sign*.805))<.25
  print(name,label,'selected residual',round(float(np.max(abs(xs-sign*.805))),3),'median',round(float(np.median(xs)),3),'vertices',len(ix))
  fr.append(dict(label=label,model=m['model'],src=str(src.relative_to(r)).replace(chr(92),'/'),position=m['position'],rotation=m['rotation'],side=sign,groups=ids,groupVertices=[len(g[i]) for i in ids],vertices=ix,path='plus' if k==0 else 'minus'))
 results.append(dict(name=name,direction=s,plus=entry['plus'],minus=entry['minus'],branchSide=-1,fragments=fr))
(out/'manual-slip-matches.json').write_text(json.dumps(results,indent=2),encoding='utf8')
print('TOTAL',len(results))