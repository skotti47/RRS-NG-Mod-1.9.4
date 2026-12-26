import json,pathlib,collections,sys,math,struct,copy
r=pathlib.Path(sys.argv[1]);out=pathlib.Path(sys.argv[2]);old=json.loads((r/'ng_turnouts.json').read_text(encoding='utf-8-sig'))
audit=json.loads((out/'composite-audit.json').read_text());ext=json.loads((out/'extended-audit.json').read_text());audit['families'].update(ext['families'])
simple=json.loads((out/'simple-candidates.json').read_text());composite=json.loads((out/'composite-candidates.json').read_text())
ref={l.split()[0]:l.split()[1].lstrip('/') for l in (r/'objects.ref').read_text(encoding='utf-8-sig').splitlines() if len(l.split())>=2}
def geo(p):
 d=json.loads(p.read_text());a=d['accessors'];v=d['bufferViews'];prim=d['meshes'][0]['primitives'][0];bu=[(p.parent/b['uri'].replace(chr(92),'/')).read_bytes() for b in d['buffers']]
 def read(i):
  x=a[i];y=v[x['bufferView']];b=bu[y['buffer']];fmt={5126:'f',5125:'I',5123:'H',5121:'B'}[x['componentType']]*{'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4}[x['type']];s=struct.Struct('<'+fmt);return [s.unpack_from(b,y.get('byteOffset',0)+x.get('byteOffset',0)+k*y.get('byteStride',s.size)) for k in range(x['count'])]
 return read(prim['attributes']['POSITION'])
def displacement(p,q,phase=1):
 c,s,t=q['c'],q['s'],q['t'];x,y,z=(p[i]-t[i] for i in range(3));w=-s*x+c*z;u=max(0.,min(1.,(q['heel']-abs(w))/(q['heel']-q['tip'])));shift=q['side']*.145*phase*u*u*(3-2*u);return (q['c']*shift,0.,q['s']*shift)
def shifted(p,q):return tuple(x+y for x,y in zip(p,displacement(p,q)))
def vertices_equal(a,b,tol=0.001):
 return len(a)==len(b) and all(math.dist(x,y)<tol for x,y in zip(a,b))
def slot(c):return c['name'],c['direction']
def placement(c):return c['label'],tuple(c['position']),tuple(c['rotation']),c.get('part',0)
def good(c):return not c['used'] and c['axisDot']>=.9995 and abs(c['latErr'])<=.05 and abs(c['alongErr'])<=3.8 and abs(c['straight'])<=.12 and c['branchSign']>.15 and c['length']>=14.9 and c['startDelta']<.03
import shutil
candidate=out/'final-verified-candidate';assets=candidate/'ng_turnouts';assets.mkdir(parents=True,exist_ok=True)
current=json.loads((out/'final-slip-candidate/ng_turnouts.json').read_text());profile=json.loads((out/'final-profile-candidate/ng_turnouts.json').read_text());assert len(old['bindings'])==911 and len(current['bindings'])==913 and len(profile['bindings'])==912
assert profile['bindings'][:911]==old['bindings']
for k,v in profile['families'].items():
 if old['families'].get(k)!=v:
  assert current['families'].get(k)==old['families'].get(k);current['families'][k]=v
current['bindings'].extend(profile['bindings'][911:])
for fld in ('final-slip-candidate','final-profile-candidate'):
 for p in (out/fld/'ng_turnouts').iterdir():
  q=assets/p.name;assert not q.exists() or q.read_bytes()==p.read_bytes();shutil.copy2(p,q)
# Two ordinary repeated profiles with longitudinal-only mismatch: actual railhead cross-section audit confirms geometry.
simplef=json.loads((out/'simple-final-candidates.json').read_text());b=next(b for b in simplef if b['name']=='rg_73' and not b['used'])
assert b['dist']<4.2 and abs(b['latErr'])<.02 and b['axisDot']>=.9999 and abs(b['straight'])<.01 and b['branchSign']>.9
current['bindings'].append({k:b[k] for k in ('label','position','rotation','name','direction','plus','minus')})
def check_existing(name,reverse=False):
 bs=[x for x in composite if x['name']==name and not x['used']];assert bs; b=bs[0];label=b['label'];part=b['part'];opts=audit['families'][label][part]['options'];qs=[opts[x['variant']] for x in bs]
 assert all(x['label']==label and x['part']==part and x['position']==b['position'] and x['rotation']==b['rotation'] for x in bs)
 pos=geo(r/ref[label]);ix=sorted(set(qs[0]['vertices']))
 assert all(set(q['vertices'])==set(ix) for q in qs)
 assert all(vertices_equal([shifted(pos[i],qs[0]) for i in ix],[shifted(pos[i],q) for i in ix]) for q in qs)
 f=old['families'][label];existing=next(x for x in f['parts'] if x['id']==part)
 assert vertices_equal(geo(r/existing['blades'][0]),[pos[i] for i in ix])
 assert vertices_equal(geo(r/existing['blades'][-1]),[shifted(pos[i],qs[0]) for i in ix])
 assert not any(x['label']==label and x['position']==b['position'] and x['rotation']==b['rotation'] and x.get('part',0)==part for x in current['bindings'])
 if reverse:
  assert b['branchSign']<-.65 and abs(b['branch'])<.15 and abs(b['straight'])>.50 and abs(b['latErr'])<.025
 else:assert b['dist']<5 and abs(b['latErr'])<.02 and b['axisDot']>=.9999 and abs(b['straight'])<.02 and b['branchSign']>.28
 return b
b=check_existing('bat_318x1');current['bindings'].append({k:b[k] for k in ('label','part','position','rotation','name','direction','plus','minus')})
b=check_existing('rg_210',True);label=b['label'];assert len(old['families'][label]['parts'])==1 and not any(x['label']==label and x['position']==b['position'] and x['rotation']==b['rotation'] for x in old['bindings'])
alias='ng_reverse_rg_210_'+label;f=copy.deepcopy(old['families'][label]);f['parts'][0]['blades'].reverse();current['families'][alias]=f
x={k:b[k] for k in ('label','part','position','rotation','name','direction','plus','minus')};x['label']=alias;current['bindings'].append(x)
ml=(out/'final-slip-candidate/route1.map').read_bytes().splitlines(keepends=True);refs=(out/'final-slip-candidate/objects.ref').read_bytes()
def match(line):
 try:
  q=line.decode('utf-8-sig').strip().strip(';').split(',');return len(q)==7 and q[0]==label and [float(x) for x in q[1:4]]==b['position'] and [float(x) for x in q[4:]]==b['rotation']
 except:return False
ids=[i for i,l in enumerate(ml) if match(l)];assert len(ids)==1;idx=ids[0];ml[idx]=alias.encode('ascii')+ml[idx][len(label):];refs+=(alias+'\t/'+ref[label]+'\r\n').encode('ascii')
(candidate/'route1.map').write_bytes(b''.join(ml));(candidate/'objects.ref').write_bytes(refs)
(candidate/'ng_turnouts.json').write_text(json.dumps(current,ensure_ascii=False,indent=2),encoding='utf8')
# All previously working logical sides must remain, with exact trajectory identity.
def identity(b):return b['name'],b['direction'],b['plus'],b['minus'],tuple(b['position']),tuple(b['rotation']),b.get('part',0)
identity_old=collections.Counter(map(identity,old['bindings']));identity_new=collections.Counter(map(identity,current['bindings']))
assert not(identity_old-identity_new)
assert len(current['bindings'])==917 and len({(b['name'],b['direction']) for b in current['bindings']})==896
print('VERIFIED',len(old['bindings']),'preserved,',len(current['bindings']),'physical, 896 logical; rg73, bat318x1, rg210 reverse, tmr18, rg51/2')