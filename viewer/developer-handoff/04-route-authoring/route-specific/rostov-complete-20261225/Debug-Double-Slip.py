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
 d,pos,inds,norm,uv=geo(src);gg=groups(pos,inds);return [(gid,np.array(ix),pos[ix].astype(float)) for gid,ix in gg.items() if len(ix)>=24]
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
 if Pm['plusHits']<16 or Mm['minusHits']<16:continue
 if (Pm['label'],Pm['position'],Pm['rotation'])==(Mm['label'],Mm['position'],Mm['rotation']):continue
 if not re.match(r'^(1tr|ng_slip_)',Pm['label']) or not re.match(r'^(TSM_Jction_|2track)',Mm['label']):continue
 # Initially restrict to genuinely overlapping plain track pieces; do not touch an existing independent turnout model.
 existingplus=[x for x in j['bindings'] if x['label']==Pm['label'] and x['position']==Pm['position'] and x['rotation']==Pm['rotation']]
 if any(np.linalg.norm(np.array(entry['origin'])-path(nodes[x['name']],x['direction'],'Plus')[1][0])<15 for x in existingplus):continue
 existing=[x for x in j['bindings'] if x['label']==Mm['label'] and x['position']==Mm['position'] and x['rotation']==Mm['rotation']]
 if not existing:continue
 if any(np.linalg.norm(np.array(entry['origin'])-path(nodes[x['name']],x['direction'],'Plus')[1][0])<15 for x in existing):continue
 origin=pa[0];axis=unit(pa[1]-origin);lat=unit(np.cross(axis,[0,0,1]));up=np.cross(lat,axis);basis=np.array([lat,axis,up]);P=(pa-origin)@basis.T;M=(pb-origin)@basis.T;length=min(P[-1,1],M[-1,1],15)
 if length<14.9:continue
 delta=np.interp(length-.001,M[:,1],M[:,0])-np.interp(length-.001,P[:,1],P[:,0]);direction=1 if delta>0 else -1
 if not .30<abs(delta)<1.40:continue
 selected=[]
 for index,(m,pathxy,sign) in enumerate([(Pm,P,direction),(Mm,M,-direction)]):
  label=m['label'];loc=np.array(m['position']);R=mat(m['rotation']);src=r/(j['families'][label]['base'] if (index==1 or existingplus) else m['model'])
  try:gg=railgroups(src)
  except:break
  cand=[[],[]]
  for gid,ix,pos in gg:
   rel=(pos[:,[0,2,1]]*[1,-1,1]@R.T+loc-origin)@basis.T;mn=rel.min(axis=0);mx=rel.max(axis=0)
   if mn[1]>8.7 or mx[1]<.35 or mx[1]-mn[1]<2:continue
   z=rel[(rel[:,1]>=-1.0)&(rel[:,1]<=11)]
   if len(z)<4 or z[:,2].max()<-.07 or z[:,2].max()>.09 or z[:,2].min()<-.30 or z[:,2].min()>-.09:continue
   x=z[:,0]-np.interp(z[:,1],pathxy[:,1],pathxy[:,0])
   for jside,sgn in enumerate([sign,-sign]):
    if np.max(abs(x-sgn*.805))>.15 or not .07<np.ptp(x)<.32:continue
    cand[jside].append((gid,ix,rel,mn,mx))
  def covered(lst):
   spans=sorted([(max(.35,x[3][1]),min(8.7,x[4][1])) for x in lst]);end=.35
   for a,b in spans:
    if a>end+.03:return False
    end=max(end,b)
   return end>=8.67
  if not all(covered(x) for x in cand):
   print('REJECT coverage',name,label,[[(int(a[0]),round(float(a[3][1]),2),round(float(a[4][1]),2)) for a in c] for c in cand],flush=True);break
  if set(c[0] for c in cand[0])&set(c[0] for c in cand[1]):break
  if any(np.linalg.norm(x[2][(x[2][:,1]>.35)&(x[2][:,1]<8.7)],axis=1).size==0 and x[3][1]>=.35 and x[4][1]<=8.7 for x in cand[0]):break
  selected.append(dict(label=label,model=m['model'],src=str(src.relative_to(r)).replace(chr(92),'/'),position=m['position'],rotation=m['rotation'],side=sign,groups=[int(x[0]) for x in cand[0]],groupVertices=[len(x[1]) for x in cand[0]],vertices=sorted(map(int,np.concatenate([x[1] for x in cand[0]]))),stockGroups=[int(x[0]) for x in cand[1]],path='plus' if index==0 else 'minus'))
 if len(selected)==2:
  results.append(dict(name=name,direction=s,plus=a[0],minus=b[0],branchSide=direction,fragments=selected));print('MATCH',name,s,[(x['label'],x['groups'],x['groupVertices']) for x in selected],flush=True)
(out/'double-slip-debug.json').write_text(json.dumps(results,indent=2),encoding='utf8')
print('TOTAL',len(results))