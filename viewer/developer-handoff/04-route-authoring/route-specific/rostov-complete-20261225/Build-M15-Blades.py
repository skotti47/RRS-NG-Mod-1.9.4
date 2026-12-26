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
import copy
from PIL import Image,ImageDraw,ImageFont
candidate=out/'m15-candidate';assets=candidate/'ng_turnouts';assets.mkdir(parents=True,exist_ok=True)
current=json.loads((r/'ng_turnouts.json').read_text(encoding='utf-8-sig'))
assert len(current['bindings'])==830
def traj(n):return np.array([tuple(map(float,l.split()[:3])) for l in (r/'topology/trajectories'/(n+'.traj')).read_text().splitlines() if l.strip()])[::-1]
p=traj('track_rg_11-9');q=traj('track_rg_25-9');origin=p[0];axis=unit(p[1]-p[0]);lat=unit(np.cross(axis,[0,0,1]));up=np.cross(lat,axis);basis=np.array([lat,axis,up]);plus=(p-origin)@basis.T;minus=(q-origin)@basis.T
# Verified actual model coordinates, not arbitrary dimensions; moving limits follow standard RRS 1/9 switch blade travel.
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
plot=[]
for label,_,n,loc,angles,_ in json.loads((out/'rg_9-placements.json').read_text()):
 if label not in ('1track_40_TSM','str_rostov_4'):continue
 src=r/('models/tracks/1track_40_TSM_TBB_Rails.gltf' if label=='1track_40_TSM' else current['families'][label]['base'])
 d,pos,inds,norm,uv=geo(src);R=mat(angles);rel=to_basis(pos,R,loc);g=groups(pos,inds)
 # Select the actual measured connected rail groups, asserting the component geometry.
 desired=[(5137,38),(6140,38),(8127,62)] if label=='1track_40_TSM' else [(27049,570)]
 wanted=set()
 for gid,count in desired:
  assert gid in g and len(g[gid])==count,(label,gid)
  ix=g[gid];z=rel[ix];assert z[:,2].max()>-.05 and z[:,2].min()>-.23
  assert (z[:,0].max()<-.69 if label=='1track_40_TSM' else z[:,0].max()<1.0)
  wanted.update(ix)
 ismove=np.array([all(int(i) in wanted for i in tri) for tri in inds]);assert not any(any(int(i) in wanted for i in tri) and not yes for tri,yes in zip(inds,ismove)),'component partition'
 # Original stationary triangles retain their exact vertices and indices.
 base_indices=inds[~ismove].reshape(-1).tolist();base_verts=np.column_stack([pos,norm,uv,rel[:,1]]).tolist();moving=[];cut_count=0;area_before=0.;area_after=0.
 for tri in inds[ismove]:
  poly=[np.array(base_verts[i],dtype=float) for i in tri];area_before+=np.linalg.norm(np.cross(poly[1][:3]-poly[0][:3],poly[2][:3]-poly[0][:3]))*.5
  pre=clip(poly,t0,False);mid=clip(clip(poly,t0,True),heel,False);post=clip(poly,heel,True)
  for frag in (pre,post):
   for t in triangles(frag):
    area_after+=np.linalg.norm(np.cross(t[1][:3]-t[0][:3],t[2][:3]-t[0][:3]))*.5
    k=len(base_verts);base_verts.extend([x.tolist() for x in t]);base_indices.extend([k,k+1,k+2])
  for t in triangles(mid):
   area_after+=np.linalg.norm(np.cross(t[1][:3]-t[0][:3],t[2][:3]-t[0][:3]))*.5
   moving.extend(t);cut_count+=1
 assert abs(area_before-area_after)<1e-4,(area_before,area_after)
 assert moving and cut_count
 # Compact stationary mesh; previously animated parts remain byte-identical.
 uniq=sorted(set(base_indices));lut={x:i for i,x in enumerate(uniq)};bp,bn,bu=unpack_vertices([np.array(base_verts[i]) for i in uniq]);bi=np.array([lut[i] for i in base_indices],dtype=int).reshape(-1,3)
 tag='ngm15_'+label
 base_path=write_mesh(src,d,tag+'_base',bp,bn,bu,bi)
 vp,vn,vu=unpack_vertices(moving);raw=to_basis(vp,R,loc)
 # The two original inner rails are individually split at the blade heel. Their lateral centre follows the actual plus/minus branch.
 tr=plus if label=='1track_40_TSM' else minus
 ix=np.array(sorted(wanted));wr=rel[ix];within=(wr[:,1]>t0)&(wr[:,1]<heel)
 offset=float(np.median(wr[within,0]-np.interp(wr[within,1],tr[:,1],tr[:,0])))
 assert -.9<offset<-.65 if label=='1track_40_TSM' else .65<offset<.9
 closed_offset=.075 if label=='1track_40_TSM' else -.220
 def center(t):return float(np.interp(t,tr[:,1],tr[:,0]))+offset
 def xwarp(x,t,phase):
  return center(t)+taper(t)*(x-center(t))+(closed_offset+travel*phase)*envelope(t)
 def deform(phase):
  pp=[];nn=[]
  for a,n,z in zip(vp,vn,raw):
   x,t,h=z;w=xwarp(x,t,phase);dx=w-x;pp.append(a+delta_local((dx,0,0),R));nb=normal_basis(n,R);scale=taper(t);deriv=(xwarp(x,t+.0001,phase)-xwarp(x,t-.0001,phase))/.0002
   nb[0]/=scale;nb[1]-=deriv*nb[0];nn.append(unit(normal_local(nb,R)) if np.linalg.norm(nb)>1e-9 else n)
  return np.array(pp),np.array(nn)
 stages=[]
 for k in range(13):
  pp,nn=deform(k/12);stages.append(write_mesh(src,d,tag+'_blade_'+str(k),pp,nn,vu,np.arange(len(pp),dtype=int)))
 family=current['families'].get(label)
 if family:
  assert label=='str_rostov_4';family['base']=base_path;family['parts'].append(dict(id=2,blades=stages));part=2
 else:
  family=dict(base=base_path,parts=[dict(id=0,blades=stages)],shareMaterial=True);current['families'][label]=family;part=0
 current['bindings'].append(dict(label=label,part=part,position=loc,rotation=angles,name='rg_9',direction='bwd',plus='track_rg_11-9',minus='track_rg_25-9'))
 plot.append((label,to_basis(bp,R,loc)[bi],[(to_basis(deform(ph)[0],R,loc).reshape(-1,3,3)) for ph in (0,1)]))
 start=np.abs(raw[:,1]-t0)<.0001;end=np.abs(raw[:,1]-heel)<.0001
 assert np.max(np.linalg.norm(deform(1)[0][end]-vp[end],axis=1))<.0001
 assert np.max(np.abs((to_basis(deform(1)[0],R,loc)-to_basis(deform(0)[0],R,loc))[start,0]-.145))<.0001
 print(label,'selected original rail vertices',len(wanted),'moving triangles',cut_count,'center offset',offset,'phase travel',travel,'area conservation',area_before,area_after)
(current_path:=candidate/'ng_turnouts.json').write_text(json.dumps(current,ensure_ascii=False,indent=2),encoding='utf8')
# Top view from actual mesh triangles, for geometry verification; both phases shown.
W,H=1350,700;im=Image.new('RGB',(W,H),(24,28,32));dr=ImageDraw.Draw(im);font=ImageFont.truetype(r'C:\Windows\Fonts\segoeui.ttf',16)
for k in range(2):
 y0=k*H//2;dr.text((20,y0+4),('PLUS' if k==0 else 'MINUS')+'   M15  |  stock rails (grey), actual extracted blade portions (orange/blue)',font=font,fill='white')
 def xy(v):return (int(40+(v[1]+1)/12*(W-75)),int(y0+30+(1.35-v[0])/2.7*(H//2-65)))
 for t in range(0,12):dr.line([xy((-1.35,t,0)),xy((1.35,t,0))],fill=(48,52,55));dr.text(xy((-1.3,t,0)),str(t),font=font,fill='white')
 for label,base,stages in plot:
  for t in base:
   if t[:,1].max()<-1 or t[:,1].min()>11 or t[:,0].max()<-1.35 or t[:,0].min()>1.35 or t[:,2].min()<-.10 or t[:,2].max()>.10:continue
   dr.polygon([xy(v) for v in t],fill=(145,150,155))
  for t in stages[k]:
   if t[:,2].min()<-.10 or t[:,2].max()>.10:continue
   dr.polygon([xy(v) for v in t],fill=(246,171,66) if label=='1track_40_TSM' else (86,206,244))
im.save(out/'M15-phases.png')
print('candidate',len(current['bindings']),'physical bindings,',len({(b['name'],b['direction']) for b in current['bindings']}),'logical')