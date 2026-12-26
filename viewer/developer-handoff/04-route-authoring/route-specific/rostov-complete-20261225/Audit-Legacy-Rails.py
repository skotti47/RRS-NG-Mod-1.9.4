import pathlib,sys,json,numpy as np,math,collections,struct,xml.etree.ElementTree as ET,functools,itertools
r=pathlib.Path(sys.argv[1]);out=pathlib.Path(sys.argv[2])
def mat(angles):
 a,b,c=np.radians(-np.array(angles));Rx=np.array([[1,0,0],[0,np.cos(a),-np.sin(a)],[0,np.sin(a),np.cos(a)]]);Ry=np.array([[np.cos(b),0,np.sin(b)],[0,1,0],[-np.sin(b),0,np.cos(b)]]);Rz=np.array([[np.cos(c),-np.sin(c),0],[np.sin(c),np.cos(c),0],[0,0,1]])
 return Rz@Ry@Rx
def unit(a):return a/np.linalg.norm(a)
@functools.lru_cache(maxsize=96)
def geo(p):
 d=json.loads(p.read_text());a=d['accessors'];v=d['bufferViews'];prim=d['meshes'][0]['primitives'][0];bu=[(p.parent/b['uri'].replace(chr(92),'/')).read_bytes() for b in d['buffers']]
 def read(i):
  x=a[i];y=v[x['bufferView']];b=bu[y['buffer']];dt={5126:'<f4',5125:'<u4',5123:'<u2',5121:'u1'}[x['componentType']];n={'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4}[x['type']];sz=np.dtype(dt).itemsize;return np.ndarray((x['count'],n),dtype=dt,buffer=b,offset=y.get('byteOffset',0)+x.get('byteOffset',0),strides=(y.get('byteStride',n*sz),sz)).copy()
 pos=read(prim['attributes']['POSITION']);inds=read(prim['indices']).reshape(-1,3)
 # top near 0.31 railhead; tolerate graded track, local altitude may vary.
 vertices=pos[inds]
 # Drop triangles chiefly vertical or low sleepers and clips. Horizontal top triangle is sufficient.
 normals=np.cross(vertices[:,1]-vertices[:,0],vertices[:,2]-vertices[:,0]);den=np.linalg.norm(normals,axis=1)
 mask=(abs(normals[:,1])>den*.70)&(vertices[:,:,1].mean(axis=1)>.05)
 return pos,inds[mask]
@functools.lru_cache(None)
def bounds(p):
 try:
  d=json.loads(p.read_text());a=d['accessors'][d['meshes'][0]['primitives'][0]['attributes']['POSITION']];return np.array(a['min']),np.array(a['max'])
 except:return None
def world(pos,R,loc):return pos[..., [0,2,1]]*[1,-1,1]@R.T+loc
@functools.lru_cache(None)
def pts(n):return np.array([tuple(map(float,l.split()[:3])) for l in (r/'topology/trajectories'/(n+'.traj')).read_text().splitlines() if l.strip()])
def path(e,s,b):
 n=e.findtext(s+b+'Traj');rev=e.findtext(s+b+'TrajReversed');n=n or rev
 if not n:return None
 p=pts(n)
 if (s=='bwd')!=bool(rev):p=p[::-1]
 return n,p
refs={l.split()[0]:l.split()[1].lstrip('/') for l in (r/'objects.ref').read_text(encoding='utf-8-sig').splitlines() if len(l.split())>=2}
rows=[];grid=collections.defaultdict(list);cell=32
for line in (r/'topology/map/route1.map').read_text(encoding='utf-8-sig').splitlines():
 q=line.strip(';').split(',');label=q[0];refp=refs.get(label,'')
 if len(q)!=7 or '/tracks/' not in refp or 'nasip' in refp.lower() or 'motor' in refp.lower():continue
 try:loc=np.array(list(map(float,q[1:4])));angles=list(map(float,q[4:]));R=mat(angles);p=r/refp;bb=bounds(p)
 except:continue
 if bb is None:continue
 corners=np.array(list(itertools.product(*zip(bb[0],bb[1]))));w=world(corners,R,loc);mn=w.min(axis=0);mx=w.max(axis=0);i=len(rows);rows.append((label,p,loc,angles,R,mn,mx))
 for x in range(math.floor(mn[0]/cell),math.floor(mx[0]/cell)+1):
  for y in range(math.floor(mn[1]/cell),math.floor(mx[1]/cell)+1):grid[(x,y)].append(i)
print('track placements',len(rows),'cells',len(grid),flush=True)
current=json.loads((r/'ng_turnouts.json').read_text());old={(b['name'],b['direction']) for b in current['bindings']};outrows=[]
def intervals(tri,t,h):
 # Triangles near the actual railhead height in the target basis, sample cross section.
 a=tri[(tri[:,:,1].min(axis=1)<=t)&(tri[:,:,1].max(axis=1)>=t)&(tri[:,:,2].mean(axis=1)>h-.09)&(tri[:,:,2].mean(axis=1)<h+.09)]
 if not len(a):return []
 lo=[];hi=[]
 for b in a:
  xs=[]
  for u,v in zip(b,np.roll(b,-1,axis=0)):
   if abs(u[1]-t)<1e-8:xs.append(float(u[0]))
   if (u[1]-t)*(v[1]-t)<0:xs.append(float(u[0]+(v[0]-u[0])*(t-u[1])/(v[1]-u[1])))
  if len(xs)>1:lo.append(min(xs));hi.append(max(xs))
 spans=sorted(zip(lo,hi));merged=[]
 for a,b in spans:
  if merged and a<=merged[-1][1]+.015:merged[-1][1]=max(b,merged[-1][1])
  else:merged.append([a,b])
 return [(a+b)*.5 for a,b in merged if .018<b-a<.30]
def sample(t,pp):return [float(np.interp(t,pp[:,1],pp[:,i])) for i in [0,2]]
for e in ET.parse(r/'topology/topology.xml').getroot().findall('Switch'):
 for s in ('fwd','bwd'):
  try:a,b=path(e,s,'Plus'),path(e,s,'Minus')
  except:continue
  name=e.findtext('Name')
  if not(a and b and len(a[1])>=2 and len(b[1])>=2) or (name,s) in old:continue
  origin=a[1][0];axis=unit(a[1][1]-origin);lat=unit(np.cross(axis,[0,0,1]));up=np.cross(lat,axis);basis=np.array([lat,axis,up]);P=(a[1]-origin)@basis.T;M=(b[1]-origin)@basis.T
  tmax=min(15,P[-1,1],M[-1,1]);ts=np.array([.5,1.5,3,5,7,8.5,10,12,14]);ts=ts[ts<tmax-.001]
  if len(ts)<4:outrows.append(dict(name=name,direction=s,status='short or curved trajectory',length=float(tmax)));continue
  delta=sample(ts[-1],M)[0]-sample(ts[-1],P)[0]
  side=1 if delta>0 else -1
  points=np.vstack([origin,origin+axis*(tmax+2)+lat*4,origin+axis*(tmax+2)-lat*4,origin-lat*4,origin+lat*4]);mn=points.min(axis=0);mx=points.max(axis=0);near=set()
  for x in range(math.floor(mn[0]/cell),math.floor(mx[0]/cell)+1):
   for y in range(math.floor(mn[1]/cell),math.floor(mx[1]/cell)+1):near.update(grid[(x,y)])
  cs=[]
  for i in near:
   label,p,loc,angles,R,lo,hi=rows[i]
   if np.any(hi[:2]<mn[:2]) or np.any(lo[:2]>mx[:2]):continue
   if hi[2]<origin[2]-1 or lo[2]>origin[2]+1:continue
   try:verts,inds=geo(p)
   except:continue
   rel=(world(verts,R,loc)-origin)@basis.T;tri=rel[inds]
   mask=(tri[:,:,1].max(axis=1)>0)&(tri[:,:,1].min(axis=1)<tmax)&(tri[:,:,0].max(axis=1)>-3)&(tri[:,:,0].min(axis=1)<3)
   tri=tri[mask]
   if not len(tri):continue
   hitP=[];hitM=[];details=[]
   for t in ts:
    px,ph=sample(t,P);branchx,mh=sample(t,M);xs=intervals(tri,t,(ph+mh)/2)
    dP=[min([abs(x-(px+sign*.805)) for x in xs],default=9) for sign in (-1,1)];dM=[min([abs(x-(branchx+sign*.805)) for x in xs],default=9) for sign in (-1,1)]
    hitP.extend(dP);hitM.extend(dM);details.append([float(t),[round(x,3) for x in xs]])
   sp=sum(x<.11 for x in hitP);sm=sum(x<.11 for x in hitM)
   if max(sp,sm)<3:continue
   cs.append(dict(label=label,model=str(p.relative_to(r)).replace(chr(92),'/'),position=loc.tolist(),rotation=angles,plusHits=sp,minusHits=sm,total=2*len(ts),plusError=round(float(np.mean(np.minimum(hitP,1))),3),minusError=round(float(np.mean(np.minimum(hitM,1))),3),crossSections=details))
  cs.sort(key=lambda c:(-max(c['plusHits'],c['minusHits']),min(c['plusError'],c['minusError'])))
  bestP=sorted(cs,key=lambda c:(-c['plusHits'],c['plusError']))[:3];bestM=sorted(cs,key=lambda c:(-c['minusHits'],c['minusError']))[:3]
  result=dict(name=name,direction=s,plus=a[0],minus=b[0],origin=origin.tolist(),branchSide=side,branchDeviation=float(delta),samples=len(ts),plusModels=bestP,minusModels=bestM)
  outrows.append(result);print(name,s,'P',[(c['label'],c['plusHits'],c['total']) for c in bestP],'M',[(c['label'],c['minusHits'],c['total']) for c in bestM],flush=True)
  # checkpoint
  (out/'legacy-rail-audit.json').write_text(json.dumps(outrows,indent=2),encoding='utf8')
print('TOTAL',len(outrows),flush=True)