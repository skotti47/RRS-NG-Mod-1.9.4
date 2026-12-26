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
cs=[c for c in simple+composite if good(c)]
by=collections.defaultdict(list)
for c in cs:by[slot(c)].append(c)
newfamilies=[];append=[];dedup=[];rejected=[]
for k,bs in by.items():
 groups=collections.defaultdict(list)
 for b in bs:groups[placement(b)].append(b)
 if len(groups)!=1:rejected.append((k,'ambiguous physical placements'));continue
 b=bs[0];label=b['label'];part=b.get('part',0)
 if 'variant' not in b:
  assert label in old['families']
  if len(bs)>1:
   assert all(x==b for x in bs)
   dedup.append(b)
  append.append(b);continue
 opts=audit['families'][label][part]['options'];qs=[opts[x['variant']] for x in bs];p=r/ref[label];pos=geo(p);ix=sorted(set(qs[0]['vertices']))
 if not all(set(q['vertices'])==set(ix) for q in qs):rejected.append((k,'different vertices'));continue
 if not all(vertices_equal([shifted(pos[i],qs[0]) for i in ix],[shifted(pos[i],q) for i in ix]) for q in qs):rejected.append((k,'variant movement conflict'));continue
 if label not in old['families']:newfamilies.append(b);continue
 fam=old['families'][label];existing=next((x for x in fam.get('parts',[]) if x['id']==part),None)
 if not existing:rejected.append((k,'existing family missing this independent part'));continue
 ph0=geo(r/existing['blades'][0]);ph1=geo(r/existing['blades'][-1])
 if not(vertices_equal(ph0,[pos[i] for i in ix]) and vertices_equal(ph1,[shifted(pos[i],qs[0]) for i in ix])):
  rejected.append((k,'existing phase geometry differs'));continue
 append.append(b)
# No duplicate switch or physical part may be added.
allb=append+newfamilies;assert len(set(map(slot,allb)))==len(allb);assert len(set(map(placement,allb)))==len(allb)
assert not set(map(slot,allb))&set(map(slot,old['bindings']))
assert not set(map(placement,allb))&set(map(placement,old['bindings']))
def clean(b):
 keys=['label','position','rotation','name','direction','plus','minus']+(['part'] if 'part' in b else [])
 return {k:b[k] for k in keys}
audit['bindings']=newfamilies
(out/'selected-audit.json').write_text(json.dumps(audit,ensure_ascii=False,indent=2),encoding='utf8')
(out/'append-bindings.json').write_text(json.dumps([clean(b) for b in append],indent=2),encoding='utf8')
(out/'duplicate-map-row.json').write_text(json.dumps([clean(b) for b in dedup],indent=2),encoding='utf8')
(out/'selected-summary.json').write_text(json.dumps(dict(append=append,newfamilies=newfamilies,rejected=rejected),indent=2),encoding='utf8')
print('APPEND',len(append),'NEW FAMILY BINDINGS',len(newfamilies),'NEW FAMILIES',len({b['label'] for b in newfamilies}),'DEDUP',len(dedup),'REJECT',rejected,'TOTAL',len(old['bindings'])+len(allb))
for b in allb:print(b['name'],b['direction'],b['label'],b.get('part',0),b['dist'])