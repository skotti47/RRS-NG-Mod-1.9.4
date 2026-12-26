import json,struct,pathlib,collections,sys,math,copy,re
route=pathlib.Path(sys.argv[1]);out=pathlib.Path(sys.argv[2]);audit=json.loads((out/'truncated-label-audit.json').read_text());bad='2track2+2_5.5_der_TS';good='2track2+2_5.5_der_TSM';audit['families'][good]=audit['families'].pop(bad);[b.update(label=good) for b in audit['bindings']];old=json.loads((route/'ng_turnouts.json').read_text(encoding='utf-8-sig'));asset=out/'truncated-candidate'/'ng_turnouts';asset.mkdir(parents=True,exist_ok=True)
refs={}
for line in (route/'objects.ref').read_text(encoding='utf-8-sig').splitlines():
 q=line.split();
 if len(q)>1:refs[q[0]]=q[1].lstrip('/').replace(chr(92),'/')
selected=collections.defaultdict(list)
for b in audit['bindings']:selected[b['label']].append(b)
newfam={};newbind=[]
def refcoords(p,q):
 c,s,t=q['c'],q['s'],q['t'];x,y,z=(p[i]-t[i] for i in range(3));return c*x+s*z,y,-s*x+c*z

def displacement(pos,q,phase):
 x,y,z=refcoords(pos,q);tip,heel=q['tip'],q['heel'];u=max(0.,min(1.,(heel-abs(z))/(heel-tip)));shift=q['side']*.145*phase*u*u*(3-2*u);return q['c']*shift,0.,q['s']*shift

def generate(label,bs):
 p=route/refs[label];d=json.loads(p.read_text());a=d['accessors'];v=d['bufferViews'];prim=d['meshes'][0]['primitives'][0];assert len(d['nodes'])==len(d['meshes'])==len(d['meshes'][0]['primitives'])==1 and d['nodes'][0]=={'mesh':0}
 bu=[(p.parent/b['uri'].replace(chr(92),'/')).read_bytes() for b in d['buffers']]
 def read(i):
  x=a[i];y=v[x['bufferView']];b=bu[y['buffer']];fmt={5126:'f',5125:'I',5123:'H',5121:'B'}[x['componentType']]*{'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4}[x['type']];s=struct.Struct('<'+fmt);return [s.unpack_from(b,y.get('byteOffset',0)+x.get('byteOffset',0)+k*y.get('byteStride',s.size)) for k in range(x['count'])]
 pos=read(prim['attributes']['POSITION']);norm=read(prim['attributes']['NORMAL']);uv=read(prim['attributes']['TEXCOORD_0']);inds=[i[0] for i in read(prim['indices'])];assert set(prim['attributes'])=={'POSITION','NORMAL','TEXCOORD_0'}
 bypart=collections.defaultdict(list)
 for b in bs:bypart[b['part']].append(b)
 configs={};owners={}
 for i,bl in bypart.items():
  opts=audit['families'][label][i]['options'];qs=[opts[n] for n in {b['variant'] for b in bl}];q=qs[0];vertices=set(q['vertices']);assert all(set(o['vertices'])==vertices for o in qs)
  for o in qs:
   assert max(math.dist(displacement(pos[j],q,1),displacement(pos[j],o,1)) for j in vertices)<.003,'Inconsistent variant motion'
  for j in vertices:
   assert j not in owners,'Overlapping independent blades';owners[j]=i
  configs[i]=q
 partitions=collections.defaultdict(list)
 for i in range(0,len(inds),3):
  tri=inds[i:i+3];own={owners.get(j,-1) for j in tri};assert len(own)==1,'Split triangle';partitions[next(iter(own))].extend(tri)
 assert sum(map(len,partitions.values()))==len(inds)
 def write(tag,idx,q=None,phase=0):
  unique=sorted(set(idx));lookup={x:i for i,x in enumerate(unique)};pp=[];nn=[]
  for i in unique:
   x,y,z=pos[i];nx,ny,nz=norm[i]
   if q and phase:
    dx,dy,dz=displacement(pos[i],q,phase);x+=dx;y+=dy;z+=dz
    c,s=q['c'],q['s'];u,v,w=refcoords(pos[i],q);t=max(0.,min(1.,(q['heel']-abs(w))/(q['heel']-q['tip'])));deriv=q['side']*.145*phase*6*t*(1-t)*(-math.copysign(1,w))/(q['heel']-q['tip']);rx,rz=c*nx+s*nz,-s*nx+c*nz;rz-=deriv*rx;nx,nz=c*rx-s*rz,s*rx+c*rz;mag=math.sqrt(nx*nx+ny*ny+nz*nz)
    if mag>0:nx/=mag;ny/=mag;nz/=mag
   pp.append((x,y,z));nn.append((nx,ny,nz))
  data=bytearray();views=[];ac=[]
  def append(values,fmt,typ,comp,target,limits=False):
   while len(data)%4:data.append(0)
   start=len(data);sf=struct.Struct('<'+fmt)
   for val in values:data.extend(sf.pack(*val))
   views.append(dict(buffer=0,byteOffset=start,byteLength=len(data)-start,target=target));v=dict(bufferView=len(views)-1,componentType=comp,count=len(values),type=typ)
   if limits:v.update(min=[min(x[j] for x in values) for j in range(len(values[0]))],max=[max(x[j] for x in values) for j in range(len(values[0]))])
   ac.append(v)
  append(pp,'fff','VEC3',5126,34962,True);append(nn,'fff','VEC3',5126,34962);append([uv[i] for i in unique],'ff','VEC2',5126,34962);append([(lookup[i],) for i in idx],'I','SCALAR',5125,34963)
  m=copy.deepcopy(d);m['buffers']=[dict(uri=tag+'.bin',byteLength=len(data))];m['bufferViews']=views;m['accessors']=ac;m['meshes'][0]['primitives'][0]['attributes']={'POSITION':0,'NORMAL':1,'TEXCOORD_0':2};m['meshes'][0]['primitives'][0]['indices']=3
  for image in m.get('images',[]):
   if 'uri' in image and not image['uri'].startswith('data:'):image['uri']='../'+(p.parent/image['uri'].replace(chr(92),'/')).resolve().relative_to(route.resolve()).as_posix()
  (asset/(tag+'.bin')).write_bytes(data);(asset/(tag+'.gltf')).write_text(json.dumps(m,separators=(',',':')),encoding='utf-8');return 'ng_turnouts/'+tag+'.gltf'
 def write_base(tag,idx):
  # Keep original immutable vertex/UV/material data. Only index partition is new.
  m=copy.deepcopy(d);m['buffers']=[dict(b,uri='../'+(p.parent/b['uri'].replace(chr(92),'/')).resolve().relative_to(route.resolve()).as_posix()) for b in m['buffers']]
  bb=struct.pack('<'+'I'*len(idx),*idx);buf=len(m['buffers']);m['buffers'].append(dict(uri=tag+'.bin',byteLength=len(bb)))
  view=len(m['bufferViews']);m['bufferViews'].append(dict(buffer=buf,byteOffset=0,byteLength=len(bb),target=34963));accessor=len(m['accessors']);m['accessors'].append(dict(bufferView=view,componentType=5125,count=len(idx),type='SCALAR'))
  m['meshes'][0]['primitives'][0]['indices']=accessor
  for image in m.get('images',[]):
   if 'uri' in image and not image['uri'].startswith('data:'):image['uri']='../'+(p.parent/image['uri'].replace(chr(92),'/')).resolve().relative_to(route.resolve()).as_posix()
  (asset/(tag+'.bin')).write_bytes(bb);(asset/(tag+'.gltf')).write_text(json.dumps(m,separators=(',',':')),encoding='utf-8');return 'ng_turnouts/'+tag+'.gltf'
 safe=re.sub(r'[^A-Za-z0-9._+-]','_',label);base=write_base('ngc_'+safe+'_base',partitions[-1]);parts=[]
 for i,q in sorted(configs.items()):
  names=[write('ngc_'+safe+f'_p{i}_blade_{k}',partitions[i],q,k/12) for k in range(13)];parts.append(dict(id=i,blades=names))
 return dict(base=base,parts=parts,shareMaterial=True)
errors=[]
for label,bs in selected.items():
 try:f=generate(label,bs);assert label not in old['families'];newfam[label]=f;newbind.extend([{k:b[k] for k in ('label','part','position','rotation','name','direction','plus','minus')} for b in bs]);print(label,len(f['parts']),len(bs),flush=True)
 except Exception as e:errors.append([label,str(e)]);print('REJECT',label,str(e),flush=True)
manifest=copy.deepcopy(old);manifest['families'].update(newfam);manifest['bindings'].extend(newbind);manifest['generator']='RRS NG verified composite turnouts';(out/'truncated-candidate'/'ng_turnouts.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2),encoding='utf-8');(out/'truncated-generation-errors.json').write_text(json.dumps(errors,indent=2),encoding='utf-8')
print('GENERATED',len(newfam),'families',len(newbind),'bindings',sum(p.stat().st_size for p in asset.glob('*')),'asset bytes; total',len(manifest['bindings']),flush=True)
# Only the placement with two measured matches is corrected. The other unresolved placement is left intact.
rows=(route/'topology/map/route1.map').read_bytes().splitlines(keepends=True)
b=audit['bindings'][0]
def rowmatch(l):
 try:
  q=l.decode('utf-8-sig').strip().strip(';').split(',');return len(q)==7 and q[0]==bad and list(map(float,q[1:4]))==b['position'] and list(map(float,q[4:]))==b['rotation']
 except:return False
ids=[i for i,l in enumerate(rows) if rowmatch(l)];assert len(ids)==1;ix=ids[0];assert rows[ix].startswith(bad.encode()+b',');rows[ix]=good.encode()+rows[ix][len(bad):]
(out/'truncated-candidate'/'route1.map').write_bytes(b''.join(rows))
assert len(manifest['bindings'])==919 and len({(b['name'],b['direction']) for b in manifest['bindings']})==898
print('VERIFIED exact visual label repair',bad,'->',good,'kan_19, kan_21')