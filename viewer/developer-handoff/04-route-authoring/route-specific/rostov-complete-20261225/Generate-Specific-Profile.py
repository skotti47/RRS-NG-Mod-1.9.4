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
j=json.loads((r/'ng_turnouts.json').read_text());assert len(j['bindings'])==919
matches=json.loads((out/'specific-profile-matches.json').read_text())
candidate=out/'specific-profile-candidate';assets=candidate/'ng_turnouts';assets.mkdir(parents=True,exist_ok=True)
by=collections.defaultdict(list)
for opts in matches:by[opts[0]['label']].append(opts)
def displace(pos,q,k):
 R=np.array(q['matrix']);t=np.array(q['t']);x=(pos-t)@R.T;z=x[:,2];u=np.clip((q['heel']-abs(z))/(q['heel']-q['tip']),0,1);phase=1-k/12 if q['invert'] else k/12;shift=q['side']*.145*phase*u*u*(3-2*u);delta=np.column_stack([shift,np.zeros(len(shift)),np.zeros(len(shift))])@R;return pos+delta,u,z,phase
def blade(src,doc,tag,pos,norm,uv,inds,q,k):
 ix=np.unique(inds);lookup=np.full(len(pos),-1,dtype=np.int64);lookup[ix]=np.arange(len(ix));pp,u,z,phase=displace(pos[ix],q,k);nn=norm[ix].astype(float)
 R=np.array(q['matrix']);deriv=q['side']*.145*phase*6*u*(1-u)*(-np.sign(z))/(q['heel']-q['tip']);nn=nn@R.T;nn[:,2]-=deriv*nn[:,0];nn=nn@R;mag=np.linalg.norm(nn,axis=1);nn[mag>0]/=mag[mag>0,None]
 arrays=[pp.astype('<f4'),nn.astype('<f4'),uv[ix].astype('<f4'),lookup[inds].astype('<u4').reshape(-1)];bb=bytearray();views=[];ac=[]
 for i,(data,kind,ctype,target) in enumerate(zip(arrays,['VEC3','VEC3','VEC2','SCALAR'],[5126,5126,5126,5125],[34962,34962,34962,34963])):
  off=len(bb);bb.extend(data.tobytes());views.append(dict(buffer=0,byteOffset=off,byteLength=len(bb)-off,target=target));x=dict(bufferView=i,componentType=ctype,count=len(data),type=kind)
  if i==0:x.update(min=data.min(axis=0).tolist(),max=data.max(axis=0).tolist())
  ac.append(x)
 m=copy.deepcopy(doc);m['buffers']=[dict(uri=tag+'.bin',byteLength=len(bb))];m['bufferViews']=views;m['accessors']=ac;m['meshes'][0]['primitives'][0]['attributes']={'POSITION':0,'NORMAL':1,'TEXCOORD_0':2};m['meshes'][0]['primitives'][0]['indices']=3
 for im in m.get('images',[]):
  uri=im.get('uri','')
  if uri and not uri.startswith('data:'):im['uri']='../'+(src.parent/uri).resolve().relative_to(r.resolve()).as_posix()
 (assets/(tag+'.bin')).write_bytes(bb);(assets/(tag+'.gltf')).write_text(json.dumps(m,separators=(',',':')),encoding='utf8')
 return 'ng_turnouts/'+tag+'.gltf'
def base(doc,src,tag,inds):
 m=copy.deepcopy(doc);prim=m['meshes'][0]['primitives'][0];a=m['accessors'][prim['indices']];v=m['bufferViews'][a['bufferView']];buf=v['buffer']
 # URI rebasing for original stock model, all vertex and image data remains shared.
 for b in m['buffers']:b['uri']='../'+(src.parent/b['uri']).resolve().relative_to(r.resolve()).as_posix()
 for im in m.get('images',[]):
  uri=im.get('uri','')
  if uri and not uri.startswith('data:'):im['uri']='../'+(src.parent/uri).resolve().relative_to(r.resolve()).as_posix()
 bb=inds.astype('<u4').reshape(-1).tobytes()
 if sum(x['buffer']==buf for x in m['bufferViews'])==1 and sum(x['bufferView']==a['bufferView'] for x in m['accessors'])==1 and a['componentType']==5125:
  m['buffers'][buf]=dict(uri=tag+'.bin',byteLength=len(bb));v['byteOffset']=0;v['byteLength']=len(bb);a['count']=inds.size;a.pop('min',None);a.pop('max',None);a.pop('byteOffset',None)
 else:
  buf=len(m['buffers']);m['buffers'].append(dict(uri=tag+'.bin',byteLength=len(bb)));view=len(m['bufferViews']);m['bufferViews'].append(dict(buffer=buf,byteOffset=0,byteLength=len(bb),target=34963));prim['indices']=len(m['accessors']);m['accessors'].append(dict(bufferView=view,componentType=5125,count=inds.size,type='SCALAR'))
 (assets/(tag+'.bin')).write_bytes(bb);(assets/(tag+'.gltf')).write_text(json.dumps(m,separators=(',',':')),encoding='utf8');return 'ng_turnouts/'+tag+'.gltf'
errors=[];new=[]
for label,sets in by.items():
 try:
  f=j['families'].get(label,dict(base=sets[0][0]['src'],parts=[],shareMaterial=True));src=r/f['base'];assert all(opts[0]['src']==f['base'] for opts in sets)
  d,pos,inds,norm,uv=geo(src);oldparts=copy.deepcopy(f['parts']);owners=np.full(len(pos),-1,dtype=int);verified=[]
  for opts in sets:
   q=opts[0];ix=np.array(q['vertices']);assert all(x['vertices']==q['vertices'] and x['invert']==q['invert'] for x in opts)
   if not all(np.max(np.linalg.norm(displace(pos[ix],q,12)[0]-displace(pos[ix],x,12)[0],axis=1))<.003 and np.max(np.linalg.norm(displace(pos[ix],q,0)[0]-displace(pos[ix],x,0)[0],axis=1))<.003 for x in opts):
    errors.append((q['name'],'template motion disagreement'));continue
   assert np.all(owners[ix]<0),'overlapping parts'
   i=len(verified);owners[ix]=i;verified.append(q)
  if not verified:continue
  t=owners[inds];assert np.all(t[:,0]==t[:,1]) and np.all(t[:,0]==t[:,2]),'split triangle'
  baseinds=inds[t[:,0]<0];assert len(baseinds)>0
  nextpart=max((x['id'] for x in oldparts),default=-1)+1;tag='ngs_'+re.sub(r'[^A-Za-z0-9._+-]','_',label)
  nf=copy.deepcopy(f);nf['base']=base(d,src,tag+'_base',baseinds);bt=len(baseinds)
  for i,q in enumerate(verified):
   ii=inds[t[:,0]==i];assert len(ii)>0;bt+=len(ii)
   part=nextpart+i;stages=[blade(src,d,tag+'_p'+str(part)+'_blade_'+str(k),pos,norm,uv,ii,q,k) for k in range(13)];nf['parts'].append(dict(id=part,blades=stages))
   b={k:q[k] for k in ['label','position','rotation','name','direction','plus','minus']};b['part']=part;new.append(b)
   print('GENERATED',label,q['name'],q['direction'],'reverse' if q['invert'] else 'normal',len(ii),'triangles',flush=True)
  assert bt==len(inds) and nf['parts'][:len(oldparts)]==oldparts
  j['families'][label]=nf
 except Exception as e:errors.append((label,str(e)));print('ERROR',label,str(e),flush=True)
j['bindings'].extend(new)
(candidate/'ng_turnouts.json').write_text(json.dumps(j,ensure_ascii=False,indent=2),encoding='utf8')
(out/'profile-generation-errors.json').write_text(json.dumps(errors,indent=2),encoding='utf8')
print('TOTAL',len(new),'extra',len(j['bindings']),'physical',len({(b['name'],b['direction']) for b in j['bindings']}),'logical', 'errors',errors,flush=True)