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
import functools,itertools,re
j=json.loads((r/'ng_turnouts.json').read_text());legacy=json.loads((out/'legacy-rail-audit.json').read_text());old={(b['name'],b['direction']) for b in j['bindings']}
@functools.lru_cache(maxsize=12)
def railgroups(src):
 d,pos,inds,norm,uv=geo(src);gg=groups(pos,inds);return [(gid,np.array(ix),pos[ix].astype(float)) for gid,ix in gg.items() if len(ix)>=23]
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
 if (name,s) in old or not entry.get('plusModels') or not entry.get('minusModels'):continue
 a,b=path(nodes[name],s,'Plus'),path(nodes[name],s,'Minus');pa,pb=a[1],b[1]
 Pm=entry['plusModels'][0];Mm=entry['minusModels'][0]
 if Pm['plusHits']<16 or not re.match(r'^1tr',Pm['label']) or not re.fullmatch(r'TSM_Junction_1l9_[LR]_[PN]',Mm['label']):continue
 if any(any(x['label']==m['label'] and x['position']==m['position'] and x['rotation']==m['rotation'] for x in j['bindings']) for m in (Pm,Mm)):continue
 origin=pa[0];axis=unit(pa[1]-origin);lat=unit(np.cross(axis,[0,0,1]));up=np.cross(lat,axis);basis=np.array([lat,axis,up]);P=(pa-origin)@basis.T;M=(pb-origin)@basis.T;length=min(P[-1,1],M[-1,1],15)
 if length<14.9:continue
 delta=np.interp(length-.001,M[:,1],M[:,0])-np.interp(length-.001,P[:,1],P[:,0]);direction=1 if delta>0 else -1
 if not .30<abs(delta)<1.40:continue
 # Older model contains one authored blade; the second is absent and is derived from the overlaid straight rail.
 label=Mm['label'];loc=np.array(Mm['position']);R=mat(Mm['rotation']);src=r/Mm['model'];g=railgroups(src);by=collections.defaultdict(list)
 for gid,ix,pos in g:
  if len(ix) not in (163,23):continue
  rel=(pos[:,[0,2,1]]*[1,-1,1]@R.T+loc-origin)@basis.T;mn=rel.min(axis=0);mx=rel.max(axis=0)
  if not(-.6<mn[1]<2 and 7.3<mx[1]<9.8 and 7<mx[1]-mn[1]<9.3):continue
  x=rel[:,0]-np.interp(rel[:,1],P[:,1],P[:,0])
  if not np.all((x*(-direction)>.40)&(x*(-direction)<.93)):continue
  if not(-.28<mn[2] and -.065<mx[2]<.06):continue
  by[len(ix)].append((gid,ix,rel,pos))
 if len(by[163])!=1 or len(by[23])!=1:continue
 A,B=by[163][0],by[23][0]
 if abs(A[2][:,1].max()-B[2][:,1].max())>.25:continue
 t0=max(.05,float(A[2][:,1].min()));heel=float(A[2][:,1].max());val=float(np.dot(-direction*lat,np.array([1.,0,0])@R.T))
 if abs(val)<.999:continue
 selected=dict(label=label,model=Mm['model'],position=Mm['position'],rotation=Mm['rotation'],vertices=sorted(map(int,np.r_[A[1],B[1]])),groups=[int(A[0]),int(B[0])],xsign=1 if val>0 else -1,tip=float(min(abs(A[3][:,2]))),heel=float(max(abs(A[3][:,2]))))
 # Confirm full straight rail and opposing stock remain independently present throughout the selected blade length.
 label=Pm['label'];loc=np.array(Pm['position']);R=mat(Pm['rotation']);src=r/Pm['model'];cand=[[],[]]
 for gid,ix,pos in railgroups(src):
  rel=(pos[:,[0,2,1]]*[1,-1,1]@R.T+loc-origin)@basis.T;mn=rel.min(axis=0);mx=rel.max(axis=0)
  if mn[1]>heel or mx[1]<t0 or mx[1]-mn[1]<2:continue
  z=rel[(rel[:,1]>=-1)&(rel[:,1]<=11)]
  if len(z)<4 or z[:,2].max()<-.07 or z[:,2].max()>.09 or z[:,2].min()<-.30 or z[:,2].min()>-.09:continue
  x=z[:,0]-np.interp(z[:,1],P[:,1],P[:,0])
  for idx,sgn in enumerate([direction,-direction]):
   if np.max(abs(x-sgn*.805))>.15 or not .07<np.ptp(x)<.32:continue
   cand[idx].append((gid,ix,mn,mx))
 def covered(lst):
  spans=sorted([(max(t0,x[2][1]),min(heel,x[3][1])) for x in lst]);end=t0
  for a,b in spans:
   if a>end+.04:return False
   end=max(end,b)
  return end>=heel-.03
 if not all(covered(x) for x in cand):continue
 if set(c[0] for c in cand[0])&set(c[0] for c in cand[1]):continue
 straight=dict(label=label,model=Pm['model'],position=Pm['position'],rotation=Pm['rotation'],side=direction,groups=[int(x[0]) for x in cand[0]],groupVertices=[len(x[1]) for x in cand[0]],vertices=sorted(map(int,np.concatenate([x[1] for x in cand[0]]))),stockGroups=[int(x[0]) for x in cand[1]],path='plus')
 results.append(dict(name=name,direction=s,plus=a[0],minus=b[0],branchSide=direction,tip=t0,heel=heel,authored=selected,straight=straight));print('MATCH',name,s,'old blade',selected['label'],selected['xsign'],'straight',straight['label'],straight['groups'],'range',round(t0,2),round(heel,2),flush=True)
(out/'legacy-tsm-matches.json').write_text(json.dumps(results,indent=2),encoding='utf8')
print('TOTAL',len(results))