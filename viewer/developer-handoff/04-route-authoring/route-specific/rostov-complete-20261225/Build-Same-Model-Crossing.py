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
import copy,re
from PIL import Image,ImageDraw,ImageFont
candidate=out/'specific-profile-candidate';assets=candidate/'ng_turnouts';assets.mkdir(parents=True,exist_ok=True)
original=json.loads((r/'ng_turnouts.json').read_text(encoding='utf-8-sig'));current=json.loads((candidate/'ng_turnouts.json').read_text())
# Use the most recently verified candidate as base only after installation.
assert len(current['bindings'])==922 and len(original['bindings'])==919
t0=.35;heel=8.70;travel=.145
def smooth(u):u=max(0.,min(1.,u));return u*u*(3-2*u)
def taper(t):return .30+.70*smooth((t-t0)/2.8)
def envelope(t):return smooth((heel-t)/(heel-t0))
def to_basis(pos,R,loc):return (pos[..., [0,2,1]]*[1,-1,1]@R.T+loc-origin)@basis.T
def delta_local(v,R):return (np.array(v)@basis@R)[[0,2,1]]*[1,1,-1]
def normal_basis(n,R):return (n[..., [0,2,1]]*[1,-1,1]@R.T)@basis.T
def normal_local(n,R):return (n@basis@R)[[0,2,1]]*[1,1,-1]
def clip(poly,limit,keep_positive):
 if not poly:return []
 out=[]
 for a,b in zip(poly,poly[1:]+poly[:1]):
  da=a[8]-limit;db=b[8]-limit;ina=da>=-1e-8 if keep_positive else da<=1e-8;inb=db>=-1e-8 if keep_positive else db<=1e-8
  if ina:out.append(a)
  if ina!=inb and abs(da-db)>1e-12:out.append(a+(b-a)*da/(da-db))
 return out
def triangles(poly):
 for k in range(1,len(poly)-1):
  a,b,c=poly[0],poly[k],poly[k+1]
  if np.linalg.norm(np.cross(b[:3]-a[:3],c[:3]-a[:3]))>1e-10:yield a,b,c
def write_mesh(src,doc,tag,pos,norm,uv,inds):
 # One primitive, all authored material/UV data retained. No changes to original GLTF or textures.
 pos=np.asarray(pos,dtype='<f4');norm=np.asarray(norm,dtype='<f4');uv=np.asarray(uv,dtype='<f4');inds=np.asarray(inds,dtype='<u4').reshape(-1);assert len(inds)%3==0 and len(pos)>0
 b=bytearray();views=[];ac=[]
 for data,kind,ctype,target in [(pos,'VEC3',5126,34962),(norm,'VEC3',5126,34962),(uv,'VEC2',5126,34962),(inds,'SCALAR',5125,34963)]:
  off=len(b);b.extend(data.tobytes());views.append(dict(buffer=0,byteOffset=off,byteLength=len(b)-off,target=target));x=dict(bufferView=len(views)-1,componentType=ctype,count=len(data),type=kind)
  if target==34962 and len(ac)==0:x.update(min=data.min(axis=0).tolist(),max=data.max(axis=0).tolist())
  ac.append(x)
 m=copy.deepcopy(doc);m['buffers']=[dict(uri=tag+'.bin',byteLength=len(b))];m['bufferViews']=views;m['accessors']=ac;m['meshes'][0]['primitives'][0]['attributes']={'POSITION':0,'NORMAL':1,'TEXCOORD_0':2};m['meshes'][0]['primitives'][0]['indices']=3
 for im in m.get('images',[]):
  uri=im.get('uri','')
  if uri and not uri.startswith('data:'):im['uri']='../'+(src.parent/uri).resolve().relative_to(r.resolve()).as_posix()
 (assets/(tag+'.bin')).write_bytes(b);(assets/(tag+'.gltf')).write_text(json.dumps(m,separators=(',',':')),encoding='utf8')
 return 'ng_turnouts/'+tag+'.gltf'
def unpack_vertices(vv):
 pos=np.array([v[:3] for v in vv]);norm=np.array([unit(v[3:6]) if np.linalg.norm(v[3:6])>1e-9 else v[3:6] for v in vv]);uv=np.array([v[6:8] for v in vv]);return pos,norm,uv
label='str_rostov_83';src=r/original['families'][label]['base'];d,pos,inds,norm,uv=geo(src);groups0=groups(pos,inds);legacy=json.loads((out/'legacy-rail-audit.json').read_text());nodes={x.findtext('Name'):x for x in ET.parse(r/'topology/topology.xml').getroot().findall('Switch')}
def getpath(e,s,b):
 n=e.findtext(s+b+'Traj');rev=e.findtext(s+b+'TrajReversed');n=n or rev
 p=np.array([tuple(map(float,l.split()[:3])) for l in (r/'topology/trajectories'/(n+'.traj')).read_text().splitlines() if l.strip()])
 return p[::-1] if (s=='bwd')!=bool(rev) else p
manual=next(x[0] for x in json.loads((out/'specific-profile-matches.json').read_text()) if x[0]['name']=='tim_47')
owners=np.full(len(pos),-1,dtype=int);owners[manual['vertices']]=99
contexts=[]
for name,s,groupids in [('tim_35x2','fwd',(349851,223125)),('tim_33x2','bwd',(349828,331718))]:
 entry=next(x for x in legacy if x['name']==name and x['direction']==s);m=entry['plusModels'][0];assert m['label']==label and m['position']==manual['position'] and m['rotation']==manual['rotation']
 e=nodes[name];p=getpath(e,s,'Plus');q=getpath(e,s,'Minus');origin=p[0];axis=unit(p[1]-p[0]);lat=unit(np.cross(axis,[0,0,1]));up=np.cross(lat,axis);basis=np.array([lat,axis,up]);P=(p-origin)@basis.T;M=(q-origin)@basis.T
 delta=np.interp(14.99,M[:,1],M[:,0])-np.interp(14.99,P[:,1],P[:,0]);assert delta<-.35
 loc=np.array(m['position']);R=mat(m['rotation']);rel=to_basis(pos,R,loc)
 for k,gid in enumerate(groupids):
  ix=np.array(groups0[gid]);assert np.all(owners[ix]<0)
  rr=rel[ix];mn=rr.min(axis=0);mx=rr.max(axis=0);assert mn[1]<t0 and mx[1]>heel
  near=rr[(rr[:,1]>-.5)&(rr[:,1]<10)];tr=P if k==0 else M;xs=near[:,0]-np.interp(near[:,1],tr[:,1],tr[:,0]);sign=-1 if k==0 else 1
  assert np.max(abs(xs-sign*.805))<.20,(name,gid,np.min(xs),np.max(xs));assert near[:,2].max()>-.065 and near[:,2].min()>-.31 and near[:,2].max()<.08
  owners[ix]=len(contexts)
  contexts.append(dict(name=name,direction=s,plus=entry['plus'],minus=entry['minus'],position=m['position'],rotation=m['rotation'],basis=basis,origin=origin,R=R,loc=loc,rel=rel,tr=tr,sign=sign,k=k,gid=gid))
  print('GROUP',name,gid,len(ix),'center',round(float(np.median(xs)),3),flush=True)
own=owners[inds];assert np.all(own[:,0]==own[:,1]) and np.all(own[:,0]==own[:,2]),'split triangle'
base_indices=inds[own[:,0]<0].reshape(-1).tolist();base_verts=np.column_stack([pos,norm,uv,np.zeros(len(pos))]).tolist()
by=collections.defaultdict(list);areas=[]
for k,c in enumerate(contexts):
 basis=c['basis'];origin=c['origin'];R=c['R'];loc=c['loc'];tr=c['tr'];rel=c['rel']
 moving=[];area_before=0.;area_after=0.
 for tri in inds[own[:,0]==k]:
  poly=[np.array(base_verts[i],dtype=float) for i in tri]
  for i,v in zip(tri,poly):v[8]=rel[i,1]
  area_before+=np.linalg.norm(np.cross(poly[1][:3]-poly[0][:3],poly[2][:3]-poly[0][:3]))*.5
  pre=clip(poly,t0,False);mid=clip(clip(poly,t0,True),heel,False);post=clip(poly,heel,True)
  for frag in (pre,post):
   for t in triangles(frag):
    area_after+=np.linalg.norm(np.cross(t[1][:3]-t[0][:3],t[2][:3]-t[0][:3]))*.5;l=len(base_verts);base_verts.extend([x.tolist() for x in t]);base_indices.extend([l,l+1,l+2])
  for t in triangles(mid):
   area_after+=np.linalg.norm(np.cross(t[1][:3]-t[0][:3],t[2][:3]-t[0][:3]))*.5;moving.extend(t)
 assert abs(area_before-area_after)<.0001 and moving
 vp,vn,vu=unpack_vertices(moving);raw=to_basis(vp,R,loc);ix=np.where(owners==k)[0];wr=rel[ix];within=(wr[:,1]>t0)&(wr[:,1]<heel);offset=float(np.median(wr[within,0]-np.interp(wr[within,1],tr[:,1],tr[:,0])));assert .65<offset*c['sign']<.93
 c.update(vp=vp,vn=vn,vu=vu,raw=raw,offset=offset)
 by[c['name']].append(c);print('CUT',c['name'],c['gid'],len(moving)//3,'area',area_before,area_after,flush=True)
uniq=sorted(set(base_indices));lut={x:i for i,x in enumerate(uniq)};bp,bn,bu=unpack_vertices([np.array(base_verts[i]) for i in uniq]);bi=np.array([lut[i] for i in base_indices],dtype=int).reshape(-1,3)
tag='ngcross_tim_83';base_path=write_mesh(src,d,tag+'_base',bp,bn,bu,bi);family=current['families'][label];family['base']=base_path;nextpart=max(x['id'] for x in family['parts'])+1
for name,cs in by.items():
 stages=[]
 for k in range(13):
  allp=[];alln=[];allu=[]
  for c in cs:
   basis=c['basis'];origin=c['origin'];R=c['R'];loc=c['loc'];tr=c['tr'];vp=c['vp'];vn=c['vn'];vu=c['vu'];raw=c['raw'];offset=c['offset'];phase=k/12;closed_offset=.075 if c['k']==0 else -.220
   def center(t):return float(np.interp(t,tr[:,1],tr[:,0]))+offset
   def xwarp(x,t):return center(t)+taper(t)*(x-center(t))+(closed_offset+travel*phase)*envelope(t)
   pp=[];nn=[]
   for a,n,z in zip(vp,vn,raw):
    x,t,h=z;w=xwarp(x,t);dx=w-x;pp.append(a+delta_local((dx,0,0),R));nb=normal_basis(n,R);scale=taper(t);deriv=(xwarp(x,t+.0001)-xwarp(x,t-.0001))/.0002;nb[0]/=scale;nb[1]-=deriv*nb[0];nn.append(unit(normal_local(nb,R)) if np.linalg.norm(nb)>1e-9 else n)
   pp=np.array(pp);nn=np.array(nn);end=np.abs(raw[:,1]-heel)<.0001;assert end.any() and np.max(np.linalg.norm(pp[end]-vp[end],axis=1))<.0001
   allp.extend(pp);alln.extend(nn);allu.extend(vu)
  stages.append(write_mesh(src,d,tag+'_p'+str(nextpart)+'_blade_'+str(k),np.array(allp),np.array(alln),np.array(allu),np.arange(len(allp))))
 family['parts'].append(dict(id=nextpart,blades=stages));c=cs[0];current['bindings'].append(dict(label=label,part=nextpart,position=c['position'],rotation=c['rotation'],name=name,direction=c['direction'],plus=c['plus'],minus=c['minus']));nextpart+=1
(candidate/'ng_turnouts.json').write_text(json.dumps(current,ensure_ascii=False,indent=2),encoding='utf8')
print('TOTAL',len(current['bindings']),'physical',len({(b['name'],b['direction']) for b in current['bindings']}),'logical')